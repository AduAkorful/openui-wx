#pragma once

#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>

namespace openui::workbench {

enum class ResponsesService { openai, openrouter };

enum class ProviderStatus {
    complete, cancelled, connection_error, http_error, timeout, invalid_stream,
    interrupted, incomplete, refused, failed, output_limit,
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
    [[nodiscard]] bool start(ResponsesService service, std::string api_key, std::string model, std::string prompt,
                             unsigned test_port = 0);
    void cancel() noexcept;
    [[nodiscard]] bool busy() const noexcept;
    [[nodiscard]] ProviderBatch poll();

private:
    std::mutex mutex_;
    ProviderBatch pending_;
    std::jthread worker_; // Joins before the data it accesses is destroyed.
};

} // namespace openui::workbench
