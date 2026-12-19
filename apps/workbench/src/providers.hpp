#pragma once

// Provider configuration for live generation, read from the environment at launch.

#include "responses_provider.hpp"

#include <wx/string.h>

#include <array>
#include <string>

namespace openui::workbench {

struct ProviderSettings {
    ResponsesService service;
    const char* name;
    const char* key_variable;
    const char* model_variable;
    const char* default_model;
    const char* url_variable = nullptr;
    const char* default_url = nullptr;
};

// A local server has no standard model, so Local needs OPENUIWX_LOCAL_MODEL; its key is optional.
inline constexpr std::array provider_settings{
    ProviderSettings{ResponsesService::openai, "OpenAI", "OPENAI_API_KEY", "OPENAI_MODEL", "gpt-5.4-mini"},
    ProviderSettings{ResponsesService::openrouter, "OpenRouter", "OPENROUTER_API_KEY", "OPENROUTER_MODEL",
                     "openai/gpt-5.4-mini"},
    ProviderSettings{ResponsesService::local, "Local", "OPENUIWX_LOCAL_API_KEY", "OPENUIWX_LOCAL_MODEL", "",
                     "OPENUIWX_LOCAL_BASE_URL", "http://localhost:11434/v1"},
};

// The configured model, the default when unset, or empty when the value is not a plain token.
std::string provider_model(const ProviderSettings& provider);
std::string provider_base_url(const ProviderSettings& provider);
// The Responses endpoint for a local server, or empty for hosted providers and rejected URLs.
std::string provider_endpoint(const ProviderSettings& provider);
// The API key, or empty when unset or not a plain token.
std::string provider_key(const ProviderSettings& provider);
// Empty when the provider can generate; otherwise what to set before launching.
wxString provider_problem(const ProviderSettings& provider);
// A status bar message for a finished generation.
wxString result_message(ProviderResult result);

} // namespace openui::workbench
