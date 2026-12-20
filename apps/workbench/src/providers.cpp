#include "providers.hpp"

#include <algorithm>
#include <cstdlib>

namespace openui::workbench {

std::string provider_model(const ProviderSettings& provider) {
    const auto* model = std::getenv(provider.model_variable);
    if (!model || !*model) return provider.default_model;
    std::string result(model);
    if (result.size() > 256
        || !std::all_of(result.begin(), result.end(), [](unsigned char byte) { return byte > 32 && byte < 127; }))
        return {};
    return result;
}

std::string provider_base_url(const ProviderSettings& provider) {
    const auto* url = provider.url_variable ? std::getenv(provider.url_variable) : nullptr;
    return url && *url ? url : provider.default_url ? provider.default_url : "";
}

std::string provider_endpoint(const ProviderSettings& provider) {
    if (provider.service != ResponsesService::local) return {};
    return openui::workbench::local_responses_endpoint(provider_base_url(provider)).value_or(std::string{});
}

std::string provider_key(const ProviderSettings& provider) {
    const auto* key = std::getenv(provider.key_variable);
    if (!key) return {};
    std::string result(key);
    if (result.size() > 4096
        || !std::all_of(result.begin(), result.end(), [](unsigned char byte) { return byte > 32 && byte < 127; }))
        return {};
    return result;
}

// Empty when the provider can generate; otherwise what to set before launching.
wxString provider_problem(const ProviderSettings& provider) {
    if (provider.service == ResponsesService::local) {
        if (provider_model(provider).empty()) {
            return wxString::Format("Set %s to a model your local server provides (for Ollama, a name from "
                                    "\"ollama list\") before launching.",
                                    provider.model_variable);
        }
        if (provider_endpoint(provider).empty()) {
            return wxString::Format("%s must be an https URL, or http on localhost.", provider.url_variable);
        }
        return {};
    }
    if (provider_key(provider).empty()) {
        return wxString::Format("Set %s before launching to enable live generation.", provider.key_variable);
    }
    return {};
}

wxString result_message(ProviderResult result) {
    switch (result.status) {
    case ProviderStatus::complete: return "Complete";
    case ProviderStatus::cancelled: return "Cancelled";
    case ProviderStatus::connection_error: return "Connection failed";
    case ProviderStatus::http_error: return wxString::Format("Provider returned HTTP %ld", result.http_status);
    case ProviderStatus::timeout: return "Request timed out";
    case ProviderStatus::invalid_stream: return "Invalid provider stream";
    case ProviderStatus::interrupted: return "Stream interrupted";
    case ProviderStatus::incomplete: return "Provider response incomplete";
    case ProviderStatus::refused: return "Provider refused the prompt";
    case ProviderStatus::failed: return "Provider generation failed";
    case ProviderStatus::output_limit: return "Response exceeded the size limit";
    }
    return "Unexpected provider result";
}

} // namespace openui::workbench
