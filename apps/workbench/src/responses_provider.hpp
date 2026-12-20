#pragma once

#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

namespace openui::workbench {

enum class ResponsesService { openai, openrouter, local };

// Returns the Responses endpoint under an OpenAI-compatible base URL such as
// http://localhost:11434/v1, or nothing when the URL is unusable. Plain HTTP is accepted
// only for loopback hosts, so prompts and keys never cross a network unencrypted.
[[nodiscard]] std::optional<std::string> local_responses_endpoint(std::string_view base_url);

enum class ProviderStatus {
    complete,
    cancelled,
    connection_error,
    http_error,
    timeout,
    invalid_stream,
    interrupted,
    incomplete,
    refused,
    failed,
    output_limit,
};

struct ProviderResult {
    ProviderStatus status;
    long http_status = 0;
};

struct ProviderBatch {
    std::string text;
    std::optional<ProviderResult> result;
};

// One request at a time. The GUI thread owns the client and drains updates.
// The worker owns all network I/O and has no callbacks into wxWidgets.
class ResponsesProvider {
public:
    // An empty key sends no Authorization header (local servers). The endpoint is required for
    // the local service and comes from local_responses_endpoint().
    [[nodiscard]] bool start(ResponsesService service, std::string api_key, std::string model, std::string prompt,
                             unsigned test_port = 0, std::string endpoint = {});
    void cancel() noexcept;
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] ProviderBatch poll();

private:
    std::mutex mutex_;
    ProviderBatch pending_;
    std::jthread worker_; // Joins before the data it accesses is destroyed.
};

} // namespace openui::workbench
