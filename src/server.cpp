#include "server.h"
#include "app_context.h"
#include "patch_bank.h"
#include "patch.h"
#include "patch_json.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cJSON.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <glob.h>
#include <microhttpd.h>
#include <new>
#include <string>
#include <memory>
#include <vector>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr uint16_t kServerPort = 8080;
constexpr const char* kStaticRoot = "/root/bass_synth/webapp";
constexpr const char* kJsonContentType = "application/json";
constexpr const char* kBinaryContentType = "application/octet-stream";
constexpr const char* kSseContentType = "text/event-stream";
constexpr size_t kSseBlockSize = 1024;
constexpr size_t kMaxSsePendingBytes = 256 * 1024;
constexpr long kPipePollTimeoutMs = 25;
constexpr auto kSseHeartbeatInterval = std::chrono::seconds(15);
constexpr const char* kSseKeepaliveFrame = ": keepalive\n\n";
constexpr int kShutdownPumpIterations = 40;
char kEmptyBody[] = "";

struct SseClient {
    MHD_Connection* connection = nullptr;
    std::string pending;
    bool suspended = false;
    bool closing = false;
};

struct RequestContext {
    std::string body;
    std::unique_ptr<SseClient> sse_client;
};

AppContext* s_ctx = nullptr;
struct MHD_Daemon* s_daemon = nullptr;
std::atomic<bool> s_stop_requested{false};
std::vector<SseClient*> s_sse_clients;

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

constexpr uint16_t message_id(Section section, ParameterType parameter) {
    return (static_cast<uint16_t>(parameter) << 8) | static_cast<uint16_t>(section);
}

void unregister_sse_client(SseClient* client) {
    if (client == nullptr) {
        return;
    }
    s_sse_clients.erase(std::remove(s_sse_clients.begin(), s_sse_clients.end(), client),
                        s_sse_clients.end());
}

void resume_sse_client(SseClient& client) {
    if (!client.suspended) {
        return;
    }
    client.suspended = false;
    MHD_resume_connection(client.connection);
}

void close_sse_client(SseClient& client) {
    client.closing = true;
    client.pending.clear();
    resume_sse_client(client);
}

void close_all_sse_clients() {
    for (SseClient* client : s_sse_clients) {
        if (client != nullptr) {
            close_sse_client(*client);
        }
    }
}

bool any_sse_clients_suspended() {
    for (const SseClient* client : s_sse_clients) {
        if (client != nullptr && client->suspended) {
            return true;
        }
    }
    return false;
}

void append_sse_frame(SseClient& client, const std::string& frame) {
    if (client.closing) {
        return;
    }
    if (client.pending.size() + frame.size() > kMaxSsePendingBytes) {
        close_sse_client(client);
        return;
    }
    client.pending.append(frame);
    resume_sse_client(client);
}

std::string format_sse_event(const char* event_name, const std::string& data) {
    std::string frame;
    frame.reserve(std::strlen(event_name) + data.size() + 16);
    frame.append("event: ");
    frame.append(event_name);
    frame.append("\ndata: ");
    frame.append(data);
    frame.append("\n\n");
    return frame;
}

void broadcast_sse_frame(const std::string& frame) {
    if (s_sse_clients.empty()) {
        return;
    }
    for (SseClient* client : s_sse_clients) {
        if (client != nullptr) {
            append_sse_frame(*client, frame);
        }
    }
}

void broadcast_sse_event(const char* event_name, const std::string& data) {
    broadcast_sse_frame(format_sse_event(event_name, data));
}

void broadcast_sse_keepalive() {
    broadcast_sse_frame(kSseKeepaliveFrame);
}

bool serialize_patch_json(const Patch& patch, std::string& out) {
    char* json = patch_to_json(patch);
    if (json == nullptr) {
        return false;
    }
    out.assign(json);
    patch_json_free(json);
    return true;
}

bool serialize_patch_change_json(uint8_t slot, const Patch& patch, std::string& out) {
    std::string patch_json;
    if (!serialize_patch_json(patch, patch_json)) {
        return false;
    }
    out.clear();
    out.reserve(patch_json.size() + 32);
    out.append("{\"slot\":");
    out.append(std::to_string(slot));
    out.append(",\"patch\":");
    out.append(patch_json);
    out.push_back('}');
    return true;
}

ssize_t sse_content_reader(void* cls, uint64_t, char* buf, size_t max) {
    SseClient* client = static_cast<SseClient*>(cls);
    if (client == nullptr || client->closing) {
        return MHD_CONTENT_READER_END_WITH_ERROR;
    }
    if (client->pending.empty()) {
        client->suspended = true;
        MHD_suspend_connection(client->connection);
        return 0;
    }

    const size_t count = std::min(max, client->pending.size());
    std::memcpy(buf, client->pending.data(), count);
    client->pending.erase(0, count);
    client->suspended = false;
    return static_cast<ssize_t>(count);
}

bool apply_message_to_patch(Patch& patch, const SynthMessage& msg) {
    switch (message_id(msg.destination, msg.parameter)) {
        case message_id(Osc1, Waveform): patch.Osc1_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Osc2, Waveform): patch.Osc2_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Osc3, Waveform): patch.Osc3_Waveform = msg.value.value_WaveformEnum; return true;
        case message_id(Filter, Mode): patch.Filter_Mode = msg.value.value_FilterModeEnum; return true;

        case message_id(Osc1, Coarse): patch.Osc1_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc1, Fine): patch.Osc1_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc1, Gain): patch.Osc1_Gain = msg.value.value_float; return true;
        case message_id(Osc2, Coarse): patch.Osc2_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc2, Fine): patch.Osc2_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc2, Gain): patch.Osc2_Gain = msg.value.value_float; return true;
        case message_id(Osc3, Coarse): patch.Osc3_Coarse = msg.value.value_int8_t; return true;
        case message_id(Osc3, Fine): patch.Osc3_Fine = msg.value.value_int8_t; return true;
        case message_id(Osc3, Gain): patch.Osc3_Gain = msg.value.value_float; return true;

        case message_id(Filter, Resonance): patch.Filter_Resonance = msg.value.value_float; return true;
        case message_id(Filter, Cutoff): patch.Filter_Cutoff = msg.value.value_float; return true;
        case message_id(Filter, Emphasis): patch.Filter_Emphasis = msg.value.value_float; return true;
        case message_id(Filter, Attack): patch.Filter_Attack = msg.value.value_float; return true;
        case message_id(Filter, Decay): patch.Filter_Decay = msg.value.value_float; return true;
        case message_id(Filter, Sustain): patch.Filter_Sustain = msg.value.value_float; return true;
        case message_id(Filter, Release): patch.Filter_Release = msg.value.value_float; return true;

        case message_id(Amp, Gain): patch.Amp_Gain = msg.value.value_float; return true;
        case message_id(Amp, Attack): patch.Amp_Attack = msg.value.value_float; return true;
        case message_id(Amp, Decay): patch.Amp_Decay = msg.value.value_float; return true;
        case message_id(Amp, Sustain): patch.Amp_Sustain = msg.value.value_float; return true;
        case message_id(Amp, Release): patch.Amp_Release = msg.value.value_float; return true;

        case message_id(Glide, GlideTime): patch.Glide_GlideTime = msg.value.value_float; return true;
        case message_id(Glide, Mode): patch.Glide_Mode = static_cast<GlideModeEnum>(msg.value.value_uint8_t); return true;
        case message_id(Mono, EnvelopeLegato): patch.Mono_EnvelopeLegato = msg.value.value_uint8_t; return true;

        case message_id(Unison, UnisonDetune): patch.Unison_UnisonDetune = msg.value.value_float; return true;
        case message_id(Unison, UnisonSpread): patch.Unison_UnisonSpread = msg.value.value_float; return true;

        case message_id(Lfo, Waveform): patch.lfo_config.waveform = static_cast<LfoWaveform>(msg.value.value_uint8_t); return true;
        case message_id(Lfo, Rate): patch.lfo_config.rate_hz = msg.value.value_float; return true;
        case message_id(Lfo, Sync): patch.lfo_config.sync = (msg.value.value_uint8_t != 0); return true;
        case message_id(Lfo, Retrig): patch.lfo_config.retrigger = (msg.value.value_uint8_t != 0); return true;

        case message_id(Distortion, Enabled): patch.effects_config.distortion.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Distortion, Drive): patch.effects_config.distortion.drive = msg.value.value_float; return true;
        case message_id(Distortion, Level): patch.effects_config.distortion.level = msg.value.value_float; return true;

        case message_id(Chorus, Enabled): patch.effects_config.chorus.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Chorus, Rate): patch.effects_config.chorus.rate = msg.value.value_float; return true;
        case message_id(Chorus, Depth): patch.effects_config.chorus.depth = msg.value.value_float; return true;
        case message_id(Chorus, Mix): patch.effects_config.chorus.mix = msg.value.value_float; return true;

        case message_id(Phaser, Enabled): patch.effects_config.phaser.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Phaser, Rate): patch.effects_config.phaser.rate = msg.value.value_float; return true;
        case message_id(Phaser, Depth): patch.effects_config.phaser.depth = msg.value.value_float; return true;
        case message_id(Phaser, Feedback): patch.effects_config.phaser.feedback = msg.value.value_float; return true;
        case message_id(Phaser, Mix): patch.effects_config.phaser.mix = msg.value.value_float; return true;

        case message_id(Compressor, Enabled): patch.effects_config.compressor.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Compressor, Threshold): patch.effects_config.compressor.threshold = msg.value.value_float; return true;
        case message_id(Compressor, Ratio): patch.effects_config.compressor.ratio = msg.value.value_float; return true;
        case message_id(Compressor, Attack): patch.effects_config.compressor.attack = msg.value.value_float; return true;
        case message_id(Compressor, Release): patch.effects_config.compressor.release = msg.value.value_float; return true;
        case message_id(Compressor, PreGainDb): patch.effects_config.compressor.pre_gain_db = msg.value.value_float; return true;

        case message_id(Delay, Enabled): patch.effects_config.delay.enabled = (msg.value.value_uint8_t != 0); return true;
        case message_id(Delay, Time): patch.effects_config.delay.time = msg.value.value_float; return true;
        case message_id(Delay, Feedback): patch.effects_config.delay.feedback = msg.value.value_float; return true;
        case message_id(Delay, Mix): patch.effects_config.delay.mix = msg.value.value_float; return true;

        case message_id(ModMatrix, SlotSource):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].source = static_cast<ModSource>(msg.value.value_uint8_t);
            return true;
        case message_id(ModMatrix, SlotTarget):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].target = static_cast<ModTarget>(msg.value.value_uint8_t);
            return true;
        case message_id(ModMatrix, SlotAmount):
            if (msg.mod_slot >= N_MOD_SLOTS) return false;
            patch.mod_slots[msg.mod_slot].amount = msg.value.value_float;
            return true;

        default:
            return false;
    }
}

void broadcast_pipe_message(const SynthMessage& msg) {
    if (s_ctx == nullptr || s_ctx->patch_bank_manager.bank == nullptr) {
        return;
    }
    if (msg.destination == PatchControl && msg.parameter == LoadPatch) {
        if (msg.value.value_uint8_t >= MAX_PATCHES) {
            return;
        }
        s_ctx->current_patch_id = msg.value.value_uint8_t;
        s_ctx->patch_bank_manager.bank->current = msg.value.value_uint8_t;

        std::string payload;
        if (!serialize_patch_change_json(s_ctx->current_patch_id, s_ctx->current_patch(), payload)) {
            std::fprintf(stderr, "Failed to serialize SSE patch_change payload\n");
            return;
        }
        broadcast_sse_event("patch_change", payload);
        return;
    }

    Patch& patch = s_ctx->patch_bank_manager.bank->patches[s_ctx->current_patch_id];
    if (!apply_message_to_patch(patch, msg)) {
        return;
    }

    std::string payload;
    if (!serialize_patch_json(patch, payload)) {
        std::fprintf(stderr, "Failed to serialize SSE params_change payload\n");
        return;
    }
    broadcast_sse_event("params_change", payload);
}

bool drain_pipe_events() {
    if (s_ctx == nullptr) {
        return false;
    }

    bool drained_any = false;
    SynthMessage msg{};
    while (s_ctx->from_audio_thread.readNonRt(msg) > 0) {
        drained_any = true;
        broadcast_pipe_message(msg);
    }
    return drained_any;
}

bool pump_http_daemon_once(long max_wait_ms) {
    if (s_daemon == nullptr) {
        return false;
    }

    fd_set read_fds;
    fd_set write_fds;
    fd_set except_fds;
    FD_ZERO(&read_fds);
    FD_ZERO(&write_fds);
    FD_ZERO(&except_fds);

    MHD_socket max_fd = 0;
    if (MHD_YES != MHD_get_fdset(s_daemon, &read_fds, &write_fds, &except_fds, &max_fd)) {
        std::fprintf(stderr, "Failed to get HTTP server fd set\n");
        return false;
    }

    timeval timeout {};
    timeout.tv_sec = 0;
    timeout.tv_usec = max_wait_ms * 1000;
    MHD_UNSIGNED_LONG_LONG timeout_ms = 0;
    if (MHD_YES == MHD_get_timeout(s_daemon, &timeout_ms)) {
        const MHD_UNSIGNED_LONG_LONG bounded_ms = std::min<MHD_UNSIGNED_LONG_LONG>(
            timeout_ms,
            static_cast<MHD_UNSIGNED_LONG_LONG>(max_wait_ms));
        timeout.tv_sec = static_cast<long>(bounded_ms / 1000);
        timeout.tv_usec = static_cast<long>((bounded_ms % 1000) * 1000);
    }

    const int ready = select(static_cast<int>(max_fd) + 1,
                             &read_fds,
                             &write_fds,
                             &except_fds,
                             &timeout);
    if (ready < 0) {
        if (errno != EINTR) {
            std::fprintf(stderr, "HTTP select failed: %s\n", std::strerror(errno));
            return false;
        }
        FD_ZERO(&read_fds);
        FD_ZERO(&write_fds);
        FD_ZERO(&except_fds);
    }

    if (MHD_YES != MHD_run_from_select(s_daemon, &read_fds, &write_fds, &except_fds)) {
        std::fprintf(stderr, "HTTP server event loop failed\n");
        return false;
    }

    return true;
}

int handle_sse_request(struct MHD_Connection* connection, RequestContext& request) {
    if (request.sse_client != nullptr) {
        return MHD_YES;
    }
    if (s_stop_requested.load()) {
        return queue_empty_response(connection, MHD_HTTP_SERVICE_UNAVAILABLE, true);
    }

    auto client = std::make_unique<SseClient>();
    client->connection = connection;
    client->pending = ": connected\n\n";
    request.sse_client = std::move(client);
    s_sse_clients.push_back(request.sse_client.get());
    struct MHD_Response* response = MHD_create_response_from_callback(
        MHD_SIZE_UNKNOWN,
        kSseBlockSize,
        &sse_content_reader,
        request.sse_client.get(),
        nullptr);
    if (response == nullptr) {
        unregister_sse_client(request.sse_client.get());
        request.sse_client.reset();
        return MHD_NO;
    }

    if (MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CONTENT_TYPE, kSseContentType) ||
        MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CACHE_CONTROL, "no-cache") ||
        MHD_YES != MHD_add_response_header(response, MHD_HTTP_HEADER_CONNECTION, "keep-alive")) {
        unregister_sse_client(request.sse_client.get());
        request.sse_client.reset();
        MHD_destroy_response(response);
        return MHD_NO;
    }

    const int result = queue_response(connection, MHD_HTTP_OK, response, true);
    if (result != MHD_YES) {
        unregister_sse_client(request.sse_client.get());
        request.sse_client.reset();
    }
    return result;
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
                                   RequestContext& request) {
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

    if (is_exact_path(url, "/api/events")) {
        if (std::strcmp(method, MHD_HTTP_METHOD_GET) == 0) {
            return handle_sse_request(connection, request);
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
    RequestContext* request = static_cast<RequestContext*>(*req_cls);
    if (request != nullptr && request->sse_client != nullptr) {
        unregister_sse_client(request->sse_client.get());
    }
    delete request;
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
    s_daemon = MHD_start_daemon(MHD_USE_DEBUG | MHD_USE_SUSPEND_RESUME,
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
    auto next_sse_keepalive = std::chrono::steady_clock::now() + kSseHeartbeatInterval;

    while (!s_stop_requested.load()) {
        if (!pump_http_daemon_once(kPipePollTimeoutMs)) {
            break;
        }

        const bool drained_events = drain_pipe_events();
        if (drained_events && !s_sse_clients.empty() && MHD_YES != MHD_run(s_daemon)) {
            std::fprintf(stderr, "HTTP server SSE pump failed\n");
            break;
        }

        const auto now = std::chrono::steady_clock::now();
        if (s_sse_clients.empty()) {
            next_sse_keepalive = now + kSseHeartbeatInterval;
            continue;
        }
        if (now < next_sse_keepalive) {
            continue;
        }

        // Suspended libmicrohttpd connections do not detect disconnects until resumed,
        // so send a periodic comment frame to flush dead idle SSE clients.
        broadcast_sse_keepalive();
        if (MHD_YES != MHD_run(s_daemon)) {
            std::fprintf(stderr, "HTTP server SSE keepalive pump failed\n");
            break;
        }
        next_sse_keepalive = now + kSseHeartbeatInterval;
    }

    close_all_sse_clients();
    for (int i = 0; i < kShutdownPumpIterations && !s_sse_clients.empty(); ++i) {
        if (MHD_YES != MHD_run(s_daemon)) {
            std::fprintf(stderr, "HTTP server shutdown pump failed\n");
            break;
        }
        if (s_sse_clients.empty()) {
            break;
        }
        if (!pump_http_daemon_once(kPipePollTimeoutMs)) {
            break;
        }
    }
    if (any_sse_clients_suspended()) {
        close_all_sse_clients();
        MHD_run(s_daemon);
    }
    MHD_stop_daemon(s_daemon);
    s_daemon = nullptr;
    s_sse_clients.clear();
}
