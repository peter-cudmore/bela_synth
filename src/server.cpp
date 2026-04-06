#include "server.h"
#include "patch_bank.h"
#include "patch_json.h"
#include "midi_io.h"

#include <Bela.h>
#include <httplib.h>
#include <cJSON.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

extern Patch patch;

PatchBank patch_bank;

// Mirrors the state last sent to the synth — updated on load and live param changes.
static Patch live_patch;

// ---------- helpers -----------------------------------------------------------

static void json_response(httplib::Response& res, const char* body) {
    res.set_content(body, "application/json");
}

static void set_cors(httplib::Response& res) {
    res.set_header("Access-Control-Allow-Origin", "*");
    res.set_header("Access-Control-Allow-Methods", "GET, PUT, POST, PATCH, DELETE, OPTIONS");
    res.set_header("Access-Control-Allow-Headers", "Content-Type");
}

// ---------- patch list --------------------------------------------------------

static void handle_list_patches(const httplib::Request&, httplib::Response& res) {
    set_cors(res);

    // Use cJSON to build the slot list
    cJSON* arr = cJSON_CreateArray();
    for (int i = 0; i < MAX_PATCHES; i++) {
        const Patch& p = patch_bank.patches[i];
        bool occupied = (p.name[0] != '\0');
        cJSON* slot = cJSON_CreateObject();
        cJSON_AddNumberToObject(slot, "id",       (double)i);
        if (occupied)
            cJSON_AddStringToObject(slot, "name", p.name);
        else
            cJSON_AddNullToObject(slot, "name");
        cJSON_AddBoolToObject(slot, "occupied", occupied ? 1 : 0);
        cJSON_AddItemToArray(arr, slot);
    }
    char* json = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    if (json) {
        json_response(res, json);
        cJSON_free(json);
    } else {
        res.status = 500;
    }
}

// ---------- single patch CRUD -------------------------------------------------

static int parse_id(const httplib::Request& req) {
    const std::string& id_str = req.path_params.at("id");
    int id = atoi(id_str.c_str());
    return (id >= 0 && id < MAX_PATCHES) ? id : -1;
}

static void handle_get_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    char* json = patch_to_json(patch_bank.patches[id]);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

static void handle_put_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    Patch p = patch_bank.patches[id];
    if (!json_to_patch(req.body.c_str(), p)) {
        res.status = 400; json_response(res, "{\"error\":\"invalid json\"}"); return;
    }
    patch_bank.patches[id] = p;
    save_patch(p, (uint8_t)id);
    json_response(res, "{\"ok\":true}");
}

static void handle_delete_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    init_default_patch(patch_bank.patches[id]);
    patch_bank.patches[id].name[0] = '\0';
    json_response(res, "{\"ok\":true}");
}

static void handle_load_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    if (!select_patch(patch_bank, (uint8_t)id)) {
        res.status = 404; json_response(res, "{\"error\":\"not found\"}"); return;
    }
    live_patch = patch_bank.patches[id];
    char* json = patch_to_json(live_patch);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

// ---------- live parameters ---------------------------------------------------

static void handle_get_params(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    char* json = patch_to_json(live_patch);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

static void handle_patch_params(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    Patch updated = live_patch;
    if (!json_to_patch(req.body.c_str(), updated)) {
        res.status = 400; json_response(res, "{\"error\":\"invalid json\"}"); return;
    }
    live_patch = updated;
    apply_patch(live_patch);

    char* json = patch_to_json(live_patch);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

// ---------- SSE push ----------------------------------------------------------

struct SSEClient {
    std::mutex              mu;
    std::condition_variable cv;
    std::string             pending;
    bool                    done = false;
};

static std::mutex                               sse_registry_mu;
static std::vector<std::shared_ptr<SSEClient>>  sse_clients;

static void sse_broadcast(const char* event, const char* data) {
    std::string msg = "event: ";
    msg += event;
    msg += "\ndata: ";
    msg += data;
    msg += "\n\n";

    std::lock_guard<std::mutex> reg(sse_registry_mu);
    for (auto& c : sse_clients) {
        std::lock_guard<std::mutex> lk(c->mu);
        c->pending = msg;
        c->cv.notify_one();
    }
}

static void handle_events(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    res.set_header("Cache-Control", "no-cache");
    res.set_header("X-Accel-Buffering", "no");

    auto client = std::make_shared<SSEClient>();
    {
        std::lock_guard<std::mutex> lk(sse_registry_mu);
        sse_clients.push_back(client);
    }

    res.set_chunked_content_provider("text/event-stream",
        [client](size_t, httplib::DataSink& sink) -> bool {
            std::unique_lock<std::mutex> lk(client->mu);
            client->cv.wait(lk, [&] { return !client->pending.empty() || client->done; });
            if (client->done) { sink.done(); return false; }
            std::string msg = std::move(client->pending);
            lk.unlock();
            return sink.write(msg.c_str(), msg.size());
        },
        [client](bool) {
            {
                std::lock_guard<std::mutex> reg(sse_registry_mu);
                sse_clients.erase(
                    std::remove(sse_clients.begin(), sse_clients.end(), client),
                    sse_clients.end());
            }
            std::lock_guard<std::mutex> lk(client->mu);
            client->done = true;
            client->cv.notify_one();
        }
    );
}

void server_notify_patch_change(const Patch& p, uint8_t slot) {
    live_patch = p;

    char* patch_str = patch_to_json(p);
    if (!patch_str) return;

    // Build {"slot":N,"patch":{...}}
    cJSON* root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "slot", (double)slot);
    cJSON* patch_obj = cJSON_Parse(patch_str);
    patch_json_free(patch_str);
    if (patch_obj) cJSON_AddItemToObject(root, "patch", patch_obj);
    char* data = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!data) return;

    sse_broadcast("patch_change", data);
    cJSON_free(data);
}

// ---------- entry point -------------------------------------------------------

static httplib::Server svr;

void server_init() {
    load_all_patches(patch_bank);
    live_patch = patch_bank.patches[patch_bank.current];
}

void stop_server() {
    svr.stop();
}

void run_server() {
    // Preflight CORS for all routes
    svr.Options(".*", [](const httplib::Request&, httplib::Response& res) {
        set_cors(res);
        res.status = 204;
    });

    svr.Get ("/api/patches",             handle_list_patches);
    svr.Get ("/api/patches/:id",         handle_get_patch);
    svr.Put ("/api/patches/:id",         handle_put_patch);
    svr.Delete("/api/patches/:id",       handle_delete_patch);
    svr.Post("/api/patches/:id/load",    handle_load_patch);
    svr.Get ("/api/parameters",          handle_get_params);
    svr.Patch("/api/parameters",         handle_patch_params);
    svr.Get ("/api/events",              handle_events);
    svr.Get ("/health",                  [](const httplib::Request&, httplib::Response& res) {
        set_cors(res);
        json_response(res, "{\"ok\":true,\"server\":\"bela\"}");
    });

    // Serve webapp static files
    svr.set_mount_point("/", "/root/bass_synth/webapp");

    fprintf(stdout, "REST server listening on port 8080\n");
    if (!svr.listen("0.0.0.0", 8080)) {
        fprintf(stderr, "Failed to start HTTP server\n");
    }
}
