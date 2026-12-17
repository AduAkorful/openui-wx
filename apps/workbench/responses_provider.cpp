#include "responses_provider.hpp"

#include <curl/curl.h>
#include <json-c/json.h>

#ifndef JSON_TOKENER_VALIDATE_UTF8
#error The Workbench provider requires json-c with UTF-8 validation support
#endif

#include <algorithm>
#include <cctype>
#include <memory>
#include <string_view>
#include <utility>

namespace openui::workbench {
namespace {

constexpr std::size_t max_wire_bytes = 2 * 1024 * 1024;
constexpr std::size_t max_event_bytes = 512 * 1024;
constexpr std::size_t max_source_bytes = 256 * 1024;
constexpr int max_output_tokens = 3072;

constexpr auto instructions = R"(Generate one native OpenUI Lang program for the user's request.
Output only source, no Markdown fences, prose, HTML, JSON wrapper, scripts, URLs or tool calls.
Put the root assignment first. Use named declarations and forward references. Put each declaration on its own line.
Use these positional signatures. Arguments in brackets after a comma are optional unless they are list literals:
Stack(children [, "row" or "column"]), Card(children), InlineHeader(heading [, description]),
TextContent(text), Tag(text), Callout(variant, title, description),
Form(name, buttons, fields), FormControl(label, input [, hint]),
Input(name, placeholder, "text" [, {required: true}]), TextArea(name, placeholder, rows),
Buttons([button]), Button(label, @ToAssistant(message)), Tabs([page]), TabItem(value, title, children),
Table([column]), Col(title, values, "string" or "number"),
BarChart(labels, series, "grouped"), LineChart(labels, series, "linear"), Series(name, numbers).
Name each field uniquely in its form. Use double-quoted strings with escaping.
Example:
root = Stack([heading, report])
heading = InlineHeader("Report", "Enter a name to continue.")
report = Form("report", Buttons([submit]), [FormControl("Name", nameField)])
nameField = Input("name", "Enter name", "text", {required: true})
submit = Button("Submit", @ToAssistant("Report submitted"))
Keep the program small and use only widgets relevant to the request.)";

struct CurlLibrary {
    const CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
    ~CurlLibrary() { if (status == CURLE_OK) curl_global_cleanup(); }
};

using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

std::optional<std::string_view> string_field(json_object* value, const char* name) {
    json_object* field = nullptr;
    if (!json_object_object_get_ex(value, name, &field) || !json_object_is_type(field, json_type_string)) {
        return std::nullopt;
    }
    return std::string_view(json_object_get_string(field), json_object_get_string_len(field));
}

std::string request_body(const std::string& model, const std::string& prompt) {
    const Json body(json_object_new_object(), json_object_put);
    if (!body) return {};
    const auto add = [&body](const char* key, json_object* value) {
        if (!value) return false;
        if (json_object_object_add(body.get(), key, value) == 0) return true;
        json_object_put(value);
        return false;
    };
    if (!add("model", json_object_new_string(model.c_str()))
        || !add("instructions", json_object_new_string(instructions))
        || !add("input", json_object_new_string_len(prompt.data(), static_cast<int>(prompt.size())))
        || !add("store", json_object_new_boolean(false))
        || !add("stream", json_object_new_boolean(true))
        || !add("max_output_tokens", json_object_new_int(max_output_tokens))) return {};
    const auto* text = json_object_to_json_string_ext(body.get(), JSON_C_TO_STRING_PLAIN);
    return text ? text : "";
}

class ResponseStream {
public:
    std::optional<ProviderStatus> consume(std::string_view bytes, std::string& text) {
        if (bytes.size() > max_wire_bytes - wire_bytes_) return ProviderStatus::output_limit;
        wire_bytes_ += bytes.size();
        for (const char byte : bytes) {
            if (std::exchange(after_cr_, byte == '\r') && byte == '\n') continue;
            if (byte == '\r' || byte == '\n') {
                if (const auto result = line_end(text)) return result;
                line_.clear();
            } else {
                if (line_.size() + event_.size() == max_event_bytes) return ProviderStatus::output_limit;
                line_ += byte;
            }
        }
        return std::nullopt;
    }

private:
    std::optional<ProviderStatus> line_end(std::string& text) {
        if (line_.empty()) {
            if (event_.empty()) return std::nullopt;
            event_.pop_back(); // SSE appends one newline after each data line.
            const auto result = decode(text);
            event_.clear();
            return result;
        }
        if (line_ == "data" || line_.starts_with("data:")) {
            auto value = std::string_view(line_).substr(line_ == "data" ? 4 : 5);
            if (value.starts_with(' ')) value.remove_prefix(1);
            if (event_.size() + value.size() + 1 > max_event_bytes) return ProviderStatus::output_limit;
            event_.append(value);
            event_ += '\n';
        }
        return std::nullopt;
    }

    std::optional<ProviderStatus> decode(std::string& text) {
        if (event_.empty()) return std::nullopt;
        const std::unique_ptr<json_tokener, decltype(&json_tokener_free)> parser(json_tokener_new(), json_tokener_free);
        if (!parser) return ProviderStatus::invalid_stream;
        // Some json-c builds reject raw non-ASCII strings in strict mode.
        // Validate UTF-8 and check that the parser consumed the entire payload.
        json_tokener_set_flags(parser.get(), JSON_TOKENER_VALIDATE_UTF8);
        const Json event(json_tokener_parse_ex(parser.get(), event_.data(), static_cast<int>(event_.size())),
                         json_object_put);
        if (!event || json_tokener_get_error(parser.get()) != json_tokener_success
            || !json_object_is_type(event.get(), json_type_object)
            || std::string_view(event_).substr(json_tokener_get_parse_end(parser.get())).find_first_not_of(" \t\r\n")
                != std::string_view::npos) return ProviderStatus::invalid_stream;

        const auto type = string_field(event.get(), "type");
        if (type == "response.output_text.delta") {
            const auto delta = string_field(event.get(), "delta");
            if (!delta || delta->find('\0') != std::string_view::npos) return ProviderStatus::invalid_stream;
            if (delta->size() > max_source_bytes - source_bytes_) return ProviderStatus::output_limit;
            source_bytes_ += delta->size();
            text.append(*delta);
        } else if (type == "response.completed") {
            return source_bytes_ ? ProviderStatus::complete : ProviderStatus::invalid_stream;
        } else if (type == "response.failed" || type == "error") {
            return ProviderStatus::failed;
        } else if (type == "response.incomplete") {
            return ProviderStatus::incomplete;
        } else if (type == "response.refusal.delta" || type == "response.refusal.done") {
            return ProviderStatus::refused;
        } else if (!type) {
            return ProviderStatus::invalid_stream;
        }
        return std::nullopt;
    }

    std::string line_;
    std::string event_;
    std::size_t wire_bytes_ = 0;
    std::size_t source_bytes_ = 0;
    bool after_cr_ = false;
};

bool is_event_stream(const char* header) {
    if (!header) return false;
    constexpr std::string_view expected = "text/event-stream";
    auto media_type = std::string_view(header);
    media_type = media_type.substr(0, media_type.find(';'));
    const auto first = media_type.find_first_not_of(" \t");
    if (first == std::string_view::npos) return false;
    media_type = media_type.substr(first, media_type.find_last_not_of(" \t") - first + 1);
    return std::equal(media_type.begin(), media_type.end(), expected.begin(), expected.end(),
                      [](unsigned char a, char b) { return std::tolower(a) == b; });
}

struct Transfer {
    CURL* easy;
    std::stop_token stop;
    std::mutex& mutex;
    std::string& pending;
    ResponseStream stream;
    std::optional<ProviderStatus> terminal;

    static std::size_t write(char* bytes, std::size_t size, std::size_t count, void* data) noexcept {
        auto& self = *static_cast<Transfer*>(data);
        if (self.stop.stop_requested()) return 0;
        char* content_type = nullptr;
        long http_status = 0;
        curl_easy_getinfo(self.easy, CURLINFO_RESPONSE_CODE, &http_status);
        curl_easy_getinfo(self.easy, CURLINFO_CONTENT_TYPE, &content_type);
        if (http_status != 200 || !is_event_stream(content_type)) {
            self.terminal = ProviderStatus::invalid_stream;
            return 0;
        }

        try {
            std::string text;
            self.terminal = self.stream.consume({bytes, size * count}, text);
            if (!text.empty()) {
                std::scoped_lock lock(self.mutex);
                self.pending.append(text);
            }
        } catch (...) {
            self.terminal = ProviderStatus::invalid_stream;
        }
        return self.terminal ? 0 : size * count;
    }
};

struct Headers {
    curl_slist* list = nullptr;
    ~Headers() { curl_slist_free_all(list); }
    bool append(const char* value) {
        auto* next = curl_slist_append(list, value);
        if (!next) return false;
        list = next;
        return true;
    }
};

ProviderResult request(std::stop_token stop, std::mutex& mutex, std::string& pending,
                       const std::string& key, const std::string& model, const std::string& prompt,
                       ResponsesService service, unsigned test_port) {
    const auto body = request_body(model, prompt);
    Headers headers;
    if (body.empty() || !headers.append(("Authorization: Bearer " + key).c_str())
        || !headers.append("Content-Type: application/json") || !headers.append("Accept: text/event-stream")) {
        return {ProviderStatus::connection_error};
    }

    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy(curl_easy_init(), curl_easy_cleanup);
    const std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> multi(curl_multi_init(), curl_multi_cleanup);
    if (!easy || !multi) return {ProviderStatus::connection_error};
    const auto* remote = service == ResponsesService::openrouter ? "https://openrouter.ai/api/v1/responses"
                                                                  : "https://api.openai.com/v1/responses";
    const auto endpoint = test_port ? "http://127.0.0.1:" + std::to_string(test_port) + "/v1/responses"
                                    : std::string(remote);
    Transfer transfer{easy.get(), stop, mutex, pending, {}, {}};
    if (curl_easy_setopt(easy.get(), CURLOPT_URL, endpoint.c_str()) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_PROTOCOLS_STR, test_port ? "http" : "https") != CURLE_OK
        || (test_port && curl_easy_setopt(easy.get(), CURLOPT_NOPROXY, "*") != CURLE_OK)
        || curl_easy_setopt(easy.get(), CURLOPT_USERAGENT, "OpenUIWXWorkbench/0.1") != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_HTTPHEADER, headers.list) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_POSTFIELDS, body.c_str()) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size())) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_CONNECTTIMEOUT_MS, 10000L) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_TIMEOUT_MS, 90000L) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_NOSIGNAL, 1L) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_FAILONERROR, 1L) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_WRITEFUNCTION, &Transfer::write) != CURLE_OK
        || curl_easy_setopt(easy.get(), CURLOPT_WRITEDATA, &transfer) != CURLE_OK
        || curl_multi_add_handle(multi.get(), easy.get()) != CURLM_OK) return {ProviderStatus::connection_error};

    int running = 0;
    auto status = CURLM_OK;
    while (!stop.stop_requested()) {
        status = curl_multi_perform(multi.get(), &running);
        if (status != CURLM_OK || !running) break;
        status = curl_multi_poll(multi.get(), nullptr, 0, 100, nullptr);
        if (status != CURLM_OK) break;
    }

    CURLcode done = CURLE_RECV_ERROR;
    int queued = 0;
    if (const auto* message = curl_multi_info_read(multi.get(), &queued); message && message->msg == CURLMSG_DONE) {
        done = message->data.result;
    }
    long http_status = 0;
    curl_easy_getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &http_status);
    curl_multi_remove_handle(multi.get(), easy.get());

    if (stop.stop_requested()) return {ProviderStatus::cancelled};
    if (http_status && http_status != 200) return {ProviderStatus::http_error, http_status};
    if (transfer.terminal) return {*transfer.terminal};
    if (done == CURLE_OPERATION_TIMEDOUT) return {ProviderStatus::timeout};
    if (status != CURLM_OK || !http_status) return {ProviderStatus::connection_error};
    return {ProviderStatus::interrupted};
}

} // namespace

bool ResponsesProvider::start(ResponsesService service, std::string api_key, std::string model, std::string prompt,
                              unsigned test_port) {
    if (busy()) return false;
    static const CurlLibrary curl;
    if (curl.status != CURLE_OK || !(curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_ASYNCHDNS)) {
        return false;
    }

    try {
        worker_ = std::jthread([this, key = std::move(api_key), model = std::move(model),
                                prompt = std::move(prompt), service, test_port](std::stop_token stop) {
            ProviderResult result{ProviderStatus::connection_error};
            try {
                result = request(stop, mutex_, pending_.text, key, model, prompt, service, test_port);
            } catch (...) {
                // The exception may contain private request data. Report only a fixed status.
            }
            std::scoped_lock lock(mutex_);
            pending_.result = result;
        });
    } catch (...) {
        return false;
    }
    return true;
}

void ResponsesProvider::cancel() noexcept { worker_.request_stop(); }

bool ResponsesProvider::busy() const noexcept { return worker_.joinable(); }

ProviderBatch ResponsesProvider::poll() {
    ProviderBatch batch;
    {
        std::scoped_lock lock(mutex_);
        batch = std::exchange(pending_, {});
    }
    if (batch.result && worker_.joinable()) worker_.join();
    return batch;
}

} // namespace openui::workbench
