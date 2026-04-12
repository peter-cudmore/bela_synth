#include "server.h"
#include "app_context.h"
#include "coordinator.h"
#include "patch_bank.h"
#include "patch.h"
#include "patch_json.h"

#include <Bela.h>
#include <algorithm>
#include <atomic>
#include <cJSON.h>
#include <chrono>
#include <condition_variable>
#include <glob.h>
#include <httplib.h>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

// Set once in server_init(); accessed by all HTTP handlers and SSE helpers.
static AppContext* s_ctx = nullptr;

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
    cJSON* arr = cJSON_CreateArray();
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        for (int i = 0; i < MAX_PATCHES; i++) {
            const Patch& p = s_ctx->patch_bank.patches[i];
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

    Patch p;
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        p = s_ctx->patch_bank.patches[id];
    }
    char* json = patch_to_json(p);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

static void handle_put_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    Patch p;
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        p = s_ctx->patch_bank.patches[id];
    }
    if (!json_to_patch(req.body.c_str(), p)) {
        res.status = 400; json_response(res, "{\"error\":\"invalid json\"}"); return;
    }

    CoordinatorEvent ev{};
    ev.type  = CoordinatorEvent::Type::SavePatch;
    ev.slot  = (uint8_t)id;
    ev.patch = p;
    s_ctx->coordinator_inbox.post(ev);

    json_response(res, "{\"ok\":true}");
}

static void handle_delete_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    CoordinatorEvent ev{};
    ev.type = CoordinatorEvent::Type::ClearPatch;
    ev.slot = (uint8_t)id;
    s_ctx->coordinator_inbox.post(ev);

    json_response(res, "{\"ok\":true}");
}

static void handle_load_patch(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    int id = parse_id(req);
    if (id < 0) { res.status = 400; json_response(res, "{\"error\":\"invalid id\"}"); return; }

    Patch p;
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        p = s_ctx->patch_bank.patches[id];
    }

    CoordinatorEvent ev{};
    ev.type = CoordinatorEvent::Type::LoadPatch;
    ev.slot = (uint8_t)id;
    s_ctx->coordinator_inbox.post(ev);

    char* json = patch_to_json(p);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

static void handle_current_slot(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    cJSON* root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "slot", (double)s_ctx->patch_bank.current);
    char* json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json) { json_response(res, json); cJSON_free(json); }
    else res.status = 500;
}

// ---------- live parameters ---------------------------------------------------

static void handle_get_params(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    Patch snapshot;
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        snapshot = s_ctx->patch_bank.patches[s_ctx->patch_bank.current];
    }
    char* json = patch_to_json(snapshot);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

static void handle_patch_params(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);

    // Read current state to merge the incoming delta against.
    Patch updated;
    {
        std::shared_lock<std::shared_mutex> lk(s_ctx->patch_rwlock);
        updated = s_ctx->patch_bank.patches[s_ctx->patch_bank.current];
    }
    if (!json_to_patch(req.body.c_str(), updated)) {
        res.status = 400; json_response(res, "{\"error\":\"invalid json\"}"); return;
    }

    CoordinatorEvent ev{};
    ev.type  = CoordinatorEvent::Type::PatchDelta;
    ev.patch = updated;
    s_ctx->coordinator_inbox.post(ev);

    // Return the intended new state immediately; coordinator applies asynchronously.
    char* json = patch_to_json(updated);
    if (!json) { res.status = 500; return; }
    json_response(res, json);
    patch_json_free(json);
}

// ---------- config ------------------------------------------------------------

static void handle_get_config(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "midi_port",   s_ctx->config.midi_port);
    cJSON_AddStringToObject(root, "patches_dir", s_ctx->config.patches_dir);
    char* json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json) { json_response(res, json); cJSON_free(json); }
    else res.status = 500;
}

static void handle_put_config(const httplib::Request& req, httplib::Response& res) {
    set_cors(res);
    cJSON* body = cJSON_Parse(req.body.c_str());
    if (!body) { res.status = 400; json_response(res, "{\"error\":\"invalid json\"}"); return; }

    cJSON* v;
    v = cJSON_GetObjectItemCaseSensitive(body, "midi_port");
    if (cJSON_IsString(v) && v->valuestring)
        strncpy(s_ctx->config.midi_port, v->valuestring, sizeof(s_ctx->config.midi_port) - 1);

    v = cJSON_GetObjectItemCaseSensitive(body, "patches_dir");
    if (cJSON_IsString(v) && v->valuestring)
        strncpy(s_ctx->config.patches_dir, v->valuestring, sizeof(s_ctx->config.patches_dir) - 1);

    cJSON_Delete(body);
    config_save(s_ctx->config, CONFIG_PATH);
    json_response(res, "{\"ok\":true}");
}

// ---------- MIDI port listing -------------------------------------------------

static void handle_list_midi_ports(const httplib::Request&, httplib::Response& res) {
    set_cors(res);
    cJSON* arr = cJSON_CreateArray();

    glob_t g;
    if (glob("/dev/snd/midiC*D*", 0, nullptr, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            const char* path = g.gl_pathv[i];
            int card = -1, dev = -1;
            if (sscanf(path, "/dev/snd/midiC%dD%d", &card, &dev) == 2 && card >= 0) {
                char name_path[64];
                snprintf(name_path, sizeof(name_path), "/proc/asound/card%d/id", card);
                char card_name[64] = "";
                FILE* nf = fopen(name_path, "r");
                if (nf) {
                    fgets(card_name, sizeof(card_name), nf);
                    fclose(nf);
                    char* nl = strchr(card_name, '\n');
                    if (nl) *nl = '\0';
                }
                char hw[32];
                snprintf(hw, sizeof(hw), "hw:%d,%d,0", card, dev);
                char label[96];
                if (card_name[0])
                    snprintf(label, sizeof(label), "%s (dev %d)", card_name, dev);
                else
                    snprintf(label, sizeof(label), "%s", hw);
                cJSON* obj = cJSON_CreateObject();
                cJSON_AddStringToObject(obj, "id",   hw);
                cJSON_AddStringToObject(obj, "name", label);
                cJSON_AddItemToArray(arr, obj);
            }
        }
        globfree(&g);
    }

    char* json = cJSON_PrintUnformatted(arr);
    cJSON_Delete(arr);
    if (json) { json_response(res, json); cJSON_free(json); }
    else res.status = 500;
}

// ---------- SSE push ----------------------------------------------------------

struct SSEClient {
    std::mutex              mu;
    std::condition_variable cv;
    std::string             pending;
    bool                    done = false;
};

static std::atomic<bool>                       sse_shutdown{false};
static std::mutex                              sse_registry_mu;
static std::vector<std::shared_ptr<SSEClient>> sse_clients;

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
            client->cv.wait_for(lk, std::chrono::milliseconds(200),
                [&] { return !client->pending.empty() || client->done || sse_shutdown.load(); });
            if (client->done || sse_shutdown.load()) { sink.done(); return false; }
            if (client->pending.empty()) return true;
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

// ---------- coordinator → SSE broadcast (called from coordinator thread) ------

void server_broadcast_params_change(AppContext* ctx) {
    Patch snapshot;
    {
        std::shared_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        snapshot = ctx->patch_bank.patches[ctx->patch_bank.current];
    }
    char* json = patch_to_json(snapshot);
    if (!json) return;
    sse_broadcast("params_change", json);
    patch_json_free(json);
}

void server_broadcast_patch_change(AppContext* ctx, uint8_t slot) {
    Patch p;
    {
        std::shared_lock<std::shared_mutex> lk(ctx->patch_rwlock);
        p = ctx->patch_bank.patches[slot];
    }
    char* patch_str = patch_to_json(p);
    if (!patch_str) return;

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

void server_init(AppContext* ctx) {
    s_ctx = ctx;
    load_all_patches(ctx->patch_bank, ctx->config.patches_dir);
}

void stop_server() {
    sse_shutdown.store(true);
    svr.stop();
}

void run_server(AppContext* ctx) {
    s_ctx = ctx;

    svr.Options(".*", [](const httplib::Request&, httplib::Response& res) {
        set_cors(res);
        res.status = 204;
    });

    svr.Get ("/api/patches",             handle_list_patches);
    svr.Get ("/api/patches/:id",         handle_get_patch);
    svr.Put ("/api/patches/:id",         handle_put_patch);
    svr.Delete("/api/patches/:id",       handle_delete_patch);
    svr.Post("/api/patches/:id/load",    handle_load_patch);
    svr.Get ("/api/current-slot",         handle_current_slot);
    svr.Get ("/api/parameters",          handle_get_params);
    svr.Patch("/api/parameters",         handle_patch_params);
    svr.Get ("/api/config",              handle_get_config);
    svr.Put ("/api/config",              handle_put_config);
    svr.Get ("/api/midi-ports",          handle_list_midi_ports);
    svr.Get ("/api/events",              handle_events);
    svr.Get ("/health",                  [](const httplib::Request&, httplib::Response& res) {
        set_cors(res);
        json_response(res, "{\"ok\":true,\"server\":\"bela\"}");
    });

    svr.set_mount_point("/", "/root/bass_synth/webapp");

    fprintf(stdout, "REST server listening on port 8080\n");
    if (!svr.listen("0.0.0.0", 8080)) {
        fprintf(stderr, "Failed to start HTTP server\n");
    }
}
