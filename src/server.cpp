#include "server.h"
#include "app_context.h"
#include "patch_bank.h"
#include "patch.h"
#include "patch_json.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cJSON.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <glob.h>
#include <microhttpd.h>
#include <new>
#include <string>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr uint16_t kServerPort = 8080;
constexpr const char* kStaticRoot = "/root/bass_synth/webapp";
constexpr const char* kJsonContentType = "application/json";
constexpr const char* kBinaryContentType = "application/octet-stream";
char kEmptyBody[] = "";

struct RequestContext {
    std::string body;
};

AppContext* s_ctx = nullptr;
struct MHD_Daemon* s_daemon = nullptr;
std::atomic<bool> s_stop_requested{false};

bool is_exact_path(const char* url, const char* expected) {
    return url != nullptr && std::strcmp(url, expected) == 0;
}

bool has_prefix(const char* value, const char* prefix) {
    return value != nullptr && std::strncmp(value, prefix, std::strlen(prefix)) == 0;
}

int add_cors_headers(struct MHD_Response* response) {
    if (response == nullptr) {
        return MHD_NO;
    }
    if (MHD_YES != MHD_add_response_header(response, "Access-Control-Allow-Origin", "*")) return MHD_NO;
    if (MHD_YES != MHD_add_response_header(response, "Access-Control-Allow-Methods", "GET, PUT, POST, PATCH, DELETE, OPTIONS")) return MHD_NO;
    if (MHD_YES != MHD_add_response_header(response, "Access-Control-Allow-Headers", "Content-Type")) return MHD_NO;
    return MHD_YES;
}

int queue_response(struct MHD_Connection* connection,
                               unsigned int status,
                               struct MHD_Response* response,
                               bool add_cors) {
    if (response == nullptr) {
        return MHD_NO;
    }
    if (add_cors && MHD_YES != add_cors_headers(response)) {
        MHD_destroy_response(response);
        return MHD_NO;
    }
    const int result = MHD_queue_response(connection, status, response);
    MHD_destroy_response(response);
    return result;
}

int queue_empty_response(struct MHD_Connection* connection,
                                     unsigned int status,
                                     bool add_cors) {
    struct MHD_Response* response = MHD_create_response_from_buffer(0, kEmptyBody, MHD_RESPMEM_PERSISTENT);
    return queue_response(connection, status, response, add_cors);
}

int queue_text_response(struct MHD_Connection* connection,
                                    unsigned int status,
                                    const char* body,
                                    const char* content_type,
                                    bool add_cors) {
    const size_t body_size = body == nullptr ? 0 : std::strlen(body);
    struct MHD_Response* response = MHD_create_response_from_buffer(body_size, const_cast<char*>(body), MHD_RESPMEM_MUST_COPY);
    if (response == nullptr) {
        return MHD_NO;
    }
    if (content_type != nullptr &&
        MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CONTENT_TYPE, content_type)) {
        MHD_destroy_response(response);
        return MHD_NO;
    }
    return queue_response(connection, status, response, add_cors);
}

int queue_string_response(struct MHD_Connection* connection,
                                      unsigned int status,
                                      const std::string& body,
                                      const char* content_type,
                                      bool add_cors) {
    struct MHD_Response* response = MHD_create_response_from_buffer(body.size(), const_cast<char*>(body.data()), MHD_RESPMEM_MUST_COPY);
    if (response == nullptr) {
        return MHD_NO;
    }
    if (content_type != nullptr &&
        MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CONTENT_TYPE, content_type)) {
        MHD_destroy_response(response);
        return MHD_NO;
    }
    return queue_response(connection, status, response, add_cors);
}

int queue_json_response(struct MHD_Connection* connection,
                                    unsigned int status,
                                    const std::string& body) {
    return queue_string_response(connection, status, body, kJsonContentType, true);
}

int queue_json_response(struct MHD_Connection* connection,
                                    unsigned int status,
                                    const char* body) {
    return queue_text_response(connection, status, body, kJsonContentType, true);
}

int queue_cjson_response(struct MHD_Connection* connection,
                                     unsigned int status,
                                     cJSON* root) {
    char* json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json == nullptr) {
        return queue_empty_response(connection, MHD_HTTP_INTERNAL_SERVER_ERROR, true);
    }

    std::string body(json);
    cJSON_free(json);
    return queue_json_response(connection, status, body);
}

int queue_api_bad_request(struct MHD_Connection* connection, const char* message) {
    return queue_json_response(connection, MHD_HTTP_BAD_REQUEST, message);
}

int queue_api_not_found(struct MHD_Connection* connection) {
    return queue_empty_response(connection, MHD_HTTP_NOT_FOUND, true);
}

int queue_api_method_not_allowed(struct MHD_Connection* connection) {
    return queue_empty_response(connection, MHD_HTTP_METHOD_NOT_ALLOWED, true);
}

int queue_internal_error(struct MHD_Connection* connection, bool add_cors) {
    return queue_empty_response(connection, MHD_HTTP_INTERNAL_SERVER_ERROR, add_cors);
}

int parse_patch_id_from_path(const char* url, const char* suffix = nullptr) {
    constexpr const char* kPrefix = "/api/patches/";
    if (!has_prefix(url, kPrefix)) {
        return -1;
    }

    const char* id_start = url + std::strlen(kPrefix);
    char* end = nullptr;
    const long id = std::strtol(id_start, &end, 10);
    if (end == id_start) {
        return -1;
    }

    if (suffix == nullptr) {
        if (*end != '\0') {
            return -1;
        }
    } else if (std::strcmp(end, suffix) != 0) {
        return -1;
    }

    if (id < 0 || id >= MAX_PATCHES) {
        return -1;
    }
    return static_cast<int>(id);
}

const char* content_type_for_path(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) {
        return kBinaryContentType;
    }

    const std::string ext = path.substr(dot);
    if (ext == ".html") return "text/html; charset=utf-8";
    if (ext == ".js") return "application/javascript";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".json") return kJsonContentType;
    if (ext == ".svg") return "image/svg+xml";
    if (ext == ".png") return "image/png";
    if (ext == ".ico") return "image/x-icon";
    return kBinaryContentType;
}

bool resolve_static_path(const char* url, std::string& out_path) {
    if (url == nullptr || url[0] != '/') {
        return false;
    }

    if (std::strcmp(url, "/") == 0) {
        out_path = std::string(kStaticRoot) + "/index.html";
        return true;
    }

    out_path = kStaticRoot;
    const char* cursor = url + 1;
    while (*cursor != '\0') {
        const char* slash = std::strchr(cursor, '/');
        const size_t len = slash == nullptr ? std::strlen(cursor) : static_cast<size_t>(slash - cursor);
        if (len == 0) {
            return false;
        }

        const std::string segment(cursor, len);
        if (segment == "." || segment == ".." || segment.find('\\') != std::string::npos) {
            return false;
        }

        out_path.push_back('/');
        out_path.append(segment.data(), segment.size());

        if (slash == nullptr) {
            return true;
        }
        cursor = slash + 1;
        if (*cursor == '\0') {
            return false;
        }
    }

    return false;
}

int handle_list_patches(struct MHD_Connection* connection) {
    cJSON* arr = cJSON_CreateArray();
    if (arr == nullptr) {
        return queue_internal_error(connection, true);
    }

    for (int i = 0; i < MAX_PATCHES; ++i) {
        const Patch& patch = s_ctx->patch_bank_manager.bank->patches[i];
        const bool occupied = patch.name[0] != '\0';
        cJSON* slot = cJSON_CreateObject();
        if (slot == nullptr) {
            cJSON_Delete(arr);
            return queue_internal_error(connection, true);
        }

        cJSON_AddNumberToObject(slot, "id", static_cast<double>(i));
        if (occupied) {
            cJSON_AddStringToObject(slot, "name", patch.name);
        } else {
            cJSON_AddNullToObject(slot, "name");
        }
        cJSON_AddBoolToObject(slot, "occupied", occupied ? 1 : 0);
        cJSON_AddItemToArray(arr, slot);
    }

    return queue_cjson_response(connection, MHD_HTTP_OK, arr);
}

int handle_get_patch(struct MHD_Connection* connection, int id) {
    char* json = patch_to_json(s_ctx->patch_bank_manager.bank->patches[id]);
    if (json == nullptr) {
        return queue_internal_error(connection, true);
    }

    std::string body(json);
    patch_json_free(json);
    return queue_json_response(connection, MHD_HTTP_OK, body);
}

int handle_put_patch(struct MHD_Connection* connection, int id, const RequestContext& request) {
    Patch patch = s_ctx->patch_bank_manager.bank->patches[id];
    if (!json_to_patch(request.body.c_str(), patch)) {
        return queue_api_bad_request(connection, "{\"error\":\"invalid json\"}");
    }

    s_ctx->patch_bank_manager.bank->patches[id] = patch;
    save_patch(patch, static_cast<uint8_t>(id), s_ctx->config.patches_dir);
    s_ctx->current_patch_id = static_cast<uint8_t>(id);
    s_ctx->patch_bank_manager.bank->current = static_cast<uint8_t>(id);
    send_patch_load(s_ctx, static_cast<uint8_t>(id));
    return queue_json_response(connection, MHD_HTTP_OK, "{\"ok\":true}");
}

int handle_delete_patch(struct MHD_Connection* connection, int id) {
    init_default_patch(s_ctx->patch_bank_manager.bank->patches[id]);
    s_ctx->patch_bank_manager.bank->patches[id].name[0] = '\0';
    return queue_json_response(connection, MHD_HTTP_OK, "{\"ok\":true}");
}

int handle_load_patch(struct MHD_Connection* connection, int id) {
    s_ctx->current_patch_id = static_cast<uint8_t>(id);
    s_ctx->patch_bank_manager.bank->current = static_cast<uint8_t>(id);
    send_patch_load(s_ctx, static_cast<uint8_t>(id));

    char* json = patch_to_json(s_ctx->patch_bank_manager.bank->patches[id]);
    if (json == nullptr) {
        return queue_internal_error(connection, true);
    }

    std::string body(json);
    patch_json_free(json);
    return queue_json_response(connection, MHD_HTTP_OK, body);
}

int handle_current_slot(struct MHD_Connection* connection) {
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return queue_internal_error(connection, true);
    }
    cJSON_AddNumberToObject(root, "slot", static_cast<double>(s_ctx->current_patch_id));
    return queue_cjson_response(connection, MHD_HTTP_OK, root);
}

int handle_get_params(struct MHD_Connection* connection) {
    char* json = patch_to_json(s_ctx->current_patch());
    if (json == nullptr) {
        return queue_internal_error(connection, true);
    }

    std::string body(json);
    patch_json_free(json);
    return queue_json_response(connection, MHD_HTTP_OK, body);
}

int handle_patch_params(struct MHD_Connection* connection, const RequestContext& request) {
    Patch updated = s_ctx->current_patch();
    if (!json_to_patch(request.body.c_str(), updated)) {
        return queue_api_bad_request(connection, "{\"error\":\"invalid json\"}");
    }

    send_patch_delta(s_ctx, s_ctx->current_patch(), updated);
    s_ctx->patch_bank_manager.bank->patches[s_ctx->current_patch_id] = updated;

    char* json = patch_to_json(updated);
    if (json == nullptr) {
        return queue_internal_error(connection, true);
    }

    std::string body(json);
    patch_json_free(json);
    return queue_json_response(connection, MHD_HTTP_OK, body);
}

int handle_get_config(struct MHD_Connection* connection) {
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return queue_internal_error(connection, true);
    }
    cJSON_AddStringToObject(root, "midi_port", s_ctx->config.midi_port);
    cJSON_AddStringToObject(root, "patches_dir", s_ctx->config.patches_dir);
    return queue_cjson_response(connection, MHD_HTTP_OK, root);
}

int handle_put_config(struct MHD_Connection* connection, const RequestContext& request) {
    cJSON* body = cJSON_Parse(request.body.c_str());
    if (body == nullptr) {
        return queue_api_bad_request(connection, "{\"error\":\"invalid json\"}");
    }

    cJSON* value = cJSON_GetObjectItemCaseSensitive(body, "midi_port");
    if (cJSON_IsString(value) && value->valuestring != nullptr) {
        std::strncpy(s_ctx->config.midi_port, value->valuestring, sizeof(s_ctx->config.midi_port) - 1);
        s_ctx->config.midi_port[sizeof(s_ctx->config.midi_port) - 1] = '\0';
    }

    value = cJSON_GetObjectItemCaseSensitive(body, "patches_dir");
    if (cJSON_IsString(value) && value->valuestring != nullptr) {
        std::strncpy(s_ctx->config.patches_dir, value->valuestring, sizeof(s_ctx->config.patches_dir) - 1);
        s_ctx->config.patches_dir[sizeof(s_ctx->config.patches_dir) - 1] = '\0';
    }

    cJSON_Delete(body);
    config_save(s_ctx->config, CONFIG_PATH);
    return queue_json_response(connection, MHD_HTTP_OK, "{\"ok\":true}");
}

int handle_list_midi_ports(struct MHD_Connection* connection) {
    cJSON* arr = cJSON_CreateArray();
    if (arr == nullptr) {
        return queue_internal_error(connection, true);
    }

    glob_t matches;
    if (glob("/dev/snd/midiC*D*", 0, nullptr, &matches) == 0) {
        for (size_t i = 0; i < matches.gl_pathc; ++i) {
            const char* path = matches.gl_pathv[i];
            int card = -1;
            int dev = -1;
            if (std::sscanf(path, "/dev/snd/midiC%dD%d", &card, &dev) == 2 && card >= 0) {
                char name_path[64];
                std::snprintf(name_path, sizeof(name_path), "/proc/asound/card%d/id", card);
                char card_name[64] = "";
                FILE* name_file = std::fopen(name_path, "r");
                if (name_file != nullptr) {
                    std::fgets(card_name, sizeof(card_name), name_file);
                    std::fclose(name_file);
                    char* newline = std::strchr(card_name, '\n');
                    if (newline != nullptr) {
                        *newline = '\0';
                    }
                }

                char hw[32];
                std::snprintf(hw, sizeof(hw), "hw:%d,%d,0", card, dev);
                char label[96];
                if (card_name[0] != '\0') {
                    std::snprintf(label, sizeof(label), "%s (dev %d)", card_name, dev);
                } else {
                    std::snprintf(label, sizeof(label), "%s", hw);
                }

                cJSON* obj = cJSON_CreateObject();
                if (obj == nullptr) {
                    globfree(&matches);
                    cJSON_Delete(arr);
                    return queue_internal_error(connection, true);
                }
                cJSON_AddStringToObject(obj, "id", hw);
                cJSON_AddStringToObject(obj, "name", label);
                cJSON_AddItemToArray(arr, obj);
            }
        }
        globfree(&matches);
    }

    return queue_cjson_response(connection, MHD_HTTP_OK, arr);
}

int handle_health(struct MHD_Connection* connection) {
    return queue_json_response(connection, MHD_HTTP_OK, "{\"ok\":true,\"server\":\"bela\"}");
}

int handle_api_request(struct MHD_Connection* connection,
                                   const char* url,
                                   const char* method,
                                   const RequestContext& request) {
    if (is_exact_path(url, "/api/patches")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_list_patches(connection);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (has_prefix(url, "/api/patches/")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_POST) == 0 && has_prefix(url, "/api/patches/") && std::strstr(url, "/load") != nullptr) {
            const int id = parse_patch_id_from_path(url, "/load");
            if (id < 0) {
                return queue_api_bad_request(connection, "{\"error\":\"invalid id\"}");
            }
            return handle_load_patch(connection, id);
        }

        const int id = parse_patch_id_from_path(url);
        if (id < 0) {
            return queue_api_bad_request(connection, "{\"error\":\"invalid id\"}");
        }

        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_get_patch(connection, id);
        }
        if (std::strcmp(method, MHD_HTTP_METHOD_PUT) == 0) {
            return handle_put_patch(connection, id, request);
        }
        if (std::strcmp(method, MHD_HTTP_METHOD_DELETE) == 0) {
            return handle_delete_patch(connection, id);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (is_exact_path(url, "/api/current-slot")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_current_slot(connection);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (is_exact_path(url, "/api/parameters")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_get_params(connection);
        }
        if (std::strcmp(method, MHD_HTTP_METHOD_PATCH) == 0) {
            return handle_patch_params(connection, request);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (is_exact_path(url, "/api/config")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_get_config(connection);
        }
        if (std::strcmp(method, MHD_HTTP_METHOD_PUT) == 0) {
            return handle_put_config(connection, request);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (is_exact_path(url, "/api/midi-ports")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_list_midi_ports(connection);
        }
        return queue_api_method_not_allowed(connection);
    }

    return queue_api_not_found(connection);
}

int handle_static_request(struct MHD_Connection* connection,
                                      const char* url,
                                      const char* method) {
    if (std::strcmp(method, MHD_HTTP_METHOD_GET) != 0 &&
        std::strcmp(method, MHD_HTTP_METHOD_HEAD) != 0) {
        return queue_empty_response(connection, MHD_HTTP_METHOD_NOT_ALLOWED, false);
    }

    std::string path;
    if (!resolve_static_path(url, path)) {
        return queue_empty_response(connection, MHD_HTTP_NOT_FOUND, false);
    }

    struct stat st {};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        return queue_empty_response(connection, MHD_HTTP_NOT_FOUND, false);
    }

    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return queue_internal_error(connection, false);
    }

    struct MHD_Response* response = MHD_create_response_from_fd64(static_cast<uint64_t>(st.st_size), fd);
    if (response == nullptr) {
        close(fd);
        return MHD_NO;
    }

    if (MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CONTENT_TYPE, content_type_for_path(path))) {
        MHD_destroy_response(response);
        return MHD_NO;
    }

    return queue_response(connection, MHD_HTTP_OK, response, false);
}

void request_completed(void*, struct MHD_Connection*, void** req_cls, MHD_RequestTerminationCode) {
    delete static_cast<RequestContext*>(*req_cls);
    *req_cls = nullptr;
}

int handle_request(void*,
                               struct MHD_Connection* connection,
                               const char* url,
                               const char* method,
                               const char*,
                               const char* upload_data,
                               size_t* upload_data_size,
                               void** req_cls) {
    if (url == nullptr || method == nullptr || upload_data_size == nullptr || req_cls == nullptr) {
        return MHD_NO;
    }

    RequestContext* request = static_cast<RequestContext*>(*req_cls);
    if (request == nullptr) {
        request = new (std::nothrow) RequestContext();
        if (request == nullptr) {
            return MHD_NO;
        }
        *req_cls = request;
        return MHD_YES;
    }

    if (*upload_data_size != 0) {
        request->body.append(upload_data, *upload_data_size);
        *upload_data_size = 0;
        return MHD_YES;
    }

    if (std::strcmp(method, MHD_HTTP_METHOD_OPTIONS) == 0) {
        return queue_empty_response(connection, MHD_HTTP_NO_CONTENT, true);
    }

    if (is_exact_path(url, "/health")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_health(connection);
        }
        return queue_api_method_not_allowed(connection);
    }

    if (has_prefix(url, "/api/")) {
        return handle_api_request(connection, url, method, *request);
    }

    return handle_static_request(connection, url, method);
}

}  // namespace

void server_init(AppContext* ctx) {
    s_ctx = ctx;
    s_stop_requested.store(false);
}

void stop_server() {
    s_stop_requested.store(true);
}

void run_server(AppContext* ctx) {
    s_ctx = ctx;
    s_daemon = MHD_start_daemon(MHD_USE_DEBUG,
                                kServerPort,
                                nullptr,
                                nullptr,
                                &handle_request,
                                nullptr,
                                MHD_OPTION_NOTIFY_COMPLETED,
                                &request_completed,
                                nullptr,
                                MHD_OPTION_END);
    if (s_daemon == nullptr) {
        std::fprintf(stderr, "Failed to start HTTP server\n");
        return;
    }

    std::fprintf(stdout, "REST server listening on port %u\n", static_cast<unsigned>(kServerPort));

    while (!s_stop_requested.load()) {
        fd_set read_fds;
        fd_set write_fds;
        fd_set except_fds;
        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);
        FD_ZERO(&except_fds);

        MHD_socket max_fd = 0;
        if (MHD_YES != MHD_get_fdset(s_daemon, &read_fds, &write_fds, &except_fds, &max_fd)) {
            std::fprintf(stderr, "Failed to get HTTP server fd set\n");
            break;
        }

        timeval timeout {};
        timeval* timeout_ptr = nullptr;
        MHD_UNSIGNED_LONG_LONG timeout_ms = 0;
        if (MHD_YES == MHD_get_timeout(s_daemon, &timeout_ms)) {
            timeout.tv_sec = static_cast<long>(timeout_ms / 1000);
            timeout.tv_usec = static_cast<long>((timeout_ms % 1000) * 1000);
            timeout_ptr = &timeout;
        }

        const int ready = select(static_cast<int>(max_fd) + 1,
                                 &read_fds,
                                 &write_fds,
                                 &except_fds,
                                 timeout_ptr);
        if (ready < 0) {
            if (errno != EINTR) {
                std::fprintf(stderr, "HTTP select failed: %s\n", std::strerror(errno));
                break;
            }
            FD_ZERO(&read_fds);
            FD_ZERO(&write_fds);
            FD_ZERO(&except_fds);
        }

        if (MHD_YES != MHD_run_from_select(s_daemon, &read_fds, &write_fds, &except_fds)) {
            std::fprintf(stderr, "HTTP server event loop failed\n");
            break;
        }
    }

    MHD_stop_daemon(s_daemon);
    s_daemon = nullptr;
}
