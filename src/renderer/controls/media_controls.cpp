#include "controls/media_controls.hpp"
#include "platform/gtk_accessibility.hpp"

#include <wx/artprov.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>

namespace openui::wx::detail {
namespace {

constexpr std::size_t max_resources = 64;
constexpr std::size_t max_original_pixels = 16 * 1024 * 1024;
constexpr std::size_t max_scaled_pixels = 8 * 1024 * 1024;
constexpr std::size_t max_scaled_entries = 128;

std::size_t pixels(const wxBitmap& bitmap) {
    return static_cast<std::size_t>(bitmap.GetWidth()) * bitmap.GetHeight();
}

void set_label(wxStaticText& label, const wxString& text) {
    label.SetLabelText(text);
    label.Show(!text.empty());
}

} // namespace

bool ImageRegistry::add(std::string_view source, const wxBitmap& bitmap) {
    if (source.empty() || source.size() > 2048 || source.find('\0') != std::string_view::npos
        || !bitmap.IsOk() || bitmap.GetWidth() <= 0 || bitmap.GetHeight() <= 0
        || bitmap.GetWidth() > 2048 || bitmap.GetHeight() > 2048
        || originals_.size() >= max_resources || original_pixels_ + pixels(bitmap) > max_original_pixels) return false;
    const auto inserted = originals_.emplace(std::string(source), bitmap).second;
    if (inserted) original_pixels_ += pixels(bitmap);
    return inserted;
}

wxBitmap ImageRegistry::resolve(std::string_view source, wxWindow& window, int width, int height) {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end()) return {};
    const double scale = std::clamp(window.GetContentScaleFactor(), 1.0, 4.0);
    const auto target_width = std::clamp(static_cast<int>(window.FromDIP(width) * scale), 1, 2048);
    const auto target_height = std::clamp(static_cast<int>(window.FromDIP(height) * scale), 1, 2048);
    const auto key = std::make_tuple(found->first, target_width, target_height, static_cast<int>(scale * 100));
    if (const auto cached = scaled_.find(key); cached != scaled_.end()) return cached->second;
    const auto& original = found->second;
    const double ratio = std::min({1.0, static_cast<double>(target_width) / original.GetWidth(),
                                  static_cast<double>(target_height) / original.GetHeight()});
    const int w = std::max(1, static_cast<int>(std::lround(original.GetWidth() * ratio)));
    const int h = std::max(1, static_cast<int>(std::lround(original.GetHeight() * ratio)));
    const auto count = static_cast<std::size_t>(w) * h;
    if (scaled_.size() >= max_scaled_entries || scaled_pixels_ + count > max_scaled_pixels) return {};
    auto image = original.ConvertToImage();
    if (!image.IsOk()) return {};
    if (w != original.GetWidth() || h != original.GetHeight()) image.Rescale(w, h, wxIMAGE_QUALITY_HIGH);
    wxBitmap bitmap(image, wxBITMAP_SCREEN_DEPTH, scale);
    if (!bitmap.IsOk()) return {};
    scaled_.emplace(key, bitmap);
    scaled_pixels_ += count;
    return bitmap;
}

void ImageRegistry::clear_cache() {
    scaled_.clear();
    scaled_pixels_ = 0;
}

wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size) {
    // Only built-in wx art identifiers are used. The model's text is never
    // passed directly to an art provider as a theme name or file path.
    static const std::map<wxString, wxArtID> names{
        {"check", wxART_TICK_MARK}, {"circle-check", wxART_TICK_MARK}, {"check-circle", wxART_TICK_MARK},
        {"x", wxART_CROSS_MARK}, {"circle-x", wxART_CROSS_MARK}, {"alert-triangle", wxART_WARNING},
        {"alert-circle", wxART_WARNING}, {"info", wxART_INFORMATION}, {"help-circle", wxART_QUESTION},
        {"circle-help", wxART_QUESTION}, {"arrow-right", wxART_GO_FORWARD}, {"arrow-left", wxART_GO_BACK},
        {"arrow-up", wxART_GO_UP}, {"arrow-down", wxART_GO_DOWN}, {"chevron-right", wxART_GO_FORWARD},
        {"chevron-left", wxART_GO_BACK}, {"home", wxART_GO_HOME}, {"search", wxART_FIND},
        {"folder", wxART_FOLDER}, {"folder-open", wxART_FOLDER_OPEN}, {"file", wxART_NORMAL_FILE},
        {"save", wxART_FILE_SAVE}, {"trash", wxART_DELETE}, {"trash-2", wxART_DELETE},
        {"plus", wxART_PLUS}, {"minus", wxART_MINUS}, {"copy", wxART_COPY}, {"clipboard", wxART_PASTE},
        {"undo", wxART_UNDO}, {"redo", wxART_REDO}, {"list", wxART_LIST_VIEW},
        {"chart-bar", wxART_REPORT_VIEW}, {"bar-chart", wxART_REPORT_VIEW},
    };
    static const std::map<wxString, wxArtID> categories{
        {"finance", wxART_REPORT_VIEW}, {"charts", wxART_REPORT_VIEW}, {"files", wxART_NORMAL_FILE},
        {"navigation", wxART_GO_FORWARD}, {"help", wxART_QUESTION}, {"information", wxART_INFORMATION},
    };
    const auto native = names.find(name);
    wxArtID id;
    if (native != names.end()) id = native->second;
    else if (const auto fallback = categories.find(category); fallback != categories.end()) id = fallback->second;
    if (id.empty()) return {};
    return wxArtProvider::GetBitmapBundle(id, wxART_OTHER, wxSize(size, size));
}

MediaControl::MediaControl(wxWindow* parent)
    : wxPanel(parent), layout_(new wxBoxSizer(wxVERTICAL)),
      bitmap_(new wxStaticBitmap(this, wxID_ANY, wxBitmapBundle{})),
      caption_(new wxStaticText(this, wxID_ANY, {})),
      text_panel_(new wxPanel(this)), title_(new wxStaticText(text_panel_, wxID_ANY, {})),
      subtitle_(new wxStaticText(text_panel_, wxID_ANY, {})) {
    auto* media = new wxBoxSizer(wxVERTICAL);
    media->Add(bitmap_, 0, wxALIGN_CENTER_HORIZONTAL);
    media->Add(caption_, 0, wxEXPAND | wxTOP, FromDIP(3));
    layout_->Add(media, 0, wxALL, FromDIP(4));
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(subtitle_, 0, wxEXPAND | wxTOP, FromDIP(3));
    text_panel_->SetSizer(text);
    layout_->Add(text_panel_, 0, wxEXPAND | wxALL, FromDIP(4));
    SetSizer(layout_);
}

bool MediaControl::update(const MediaSpec& spec, ImageRegistry& images) {
    if (spec_ == spec) return false;
    const auto name = wxString::FromUTF8(spec.source.data(), spec.source.size());
    if (!spec_ || spec_->source != spec.source || spec_->icon != spec.icon
        || (spec.icon && spec_->alt != spec.alt) || spec_->width != spec.width || spec_->height != spec.height) {
        wxBitmapBundle bundle;
        if (spec.icon) {
            bundle = resolve_icon(name, spec.alt, spec.width);
        } else if (const auto bitmap = images.resolve(spec.source, *this, spec.width, spec.height); bitmap.IsOk()) {
            bundle = wxBitmapBundle::FromBitmap(bitmap);
        }
        unavailable_ = !bundle.IsOk();
        if (unavailable_) bitmap_->SetBitmap(wxBitmapBundle{});
        else bitmap_->SetBitmap(bundle);
        bitmap_->Show(!unavailable_);
    }
    const auto alt = spec.icon ? (name.empty() ? wxString("Icon") : name)
                               : (spec.alt.empty() ? wxString("Image") : spec.alt);
    bitmap_->SetName(alt);
    bitmap_->SetToolTip(alt);
#if defined(__linux__) && defined(__WXGTK3__)
    if (!unavailable_) set_gtk_accessible_name(bitmap_->GetHandle(), alt);
#endif
    const auto caption = unavailable_ ? (spec.icon ? "Icon unavailable: " + alt
                                        : (spec.alt.empty() ? wxString("Image unavailable") : "Image unavailable: " + alt))
                                      : (spec.icon ? wxString{} : spec.alt);
    set_label(*caption_, caption);
    set_label(*title_, spec.title);
    set_label(*subtitle_, spec.subtitle);
    auto font = title_->GetFont();
    font.SetWeight(spec.bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    title_->SetFont(font);
    text_panel_->Show(!spec.title.empty() || !spec.subtitle.empty());
    layout_->SetOrientation(spec.horizontal ? wxHORIZONTAL : wxVERTICAL);
    spec_ = spec;
    text_panel_->Layout();
    InvalidateBestSize();
    Layout();
    return true;
}

GalleryControl::GalleryControl(wxWindow* parent)
    : wxPanel(parent), layout_(new wxFlexGridSizer(0, 2, FromDIP(6), FromDIP(6))) {
    layout_->AddGrowableCol(0);
    layout_->AddGrowableCol(1);
    SetSizer(layout_);
}

bool GalleryControl::update(const NativeRows& data, ImageRegistry& images) {
    if (data_ == data) return false;
    while (entries_.size() > data.size()) {
        auto* entry = entries_.back();
        entries_.pop_back();
        layout_->Detach(entry);
        entry->Hide();
        entry->Destroy();
    }
    for (std::size_t i = 0; i < data.size(); ++i) {
        if (i == entries_.size()) {
            auto* entry = new MediaControl(this);
            entries_.push_back(entry);
            layout_->Add(entry, 0, wxEXPAND);
        }
        const auto& row = data[i];
        MediaSpec spec;
        spec.source = row[0].text.utf8_string();
        spec.alt = row[1].text;
        spec.subtitle = row[2].text;
        spec.width = 160;
        spec.height = 120;
        entries_[i]->update(spec, images);
    }
    data_ = data;
    InvalidateBestSize();
    Layout();
    return true;
}

bool GalleryControl::unavailable() const {
    return std::any_of(entries_.begin(), entries_.end(), [](const auto* entry) { return entry->unavailable(); });
}

} // namespace openui::wx::detail
