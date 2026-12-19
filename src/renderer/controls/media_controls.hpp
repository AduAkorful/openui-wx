#pragma once

#include "controls/data_table.hpp"

#include <wx/bitmap.h>
#include <wx/bmpbndl.h>
#include <wx/panel.h>

#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>

class wxBoxSizer;
class wxFlexGridSizer;
class wxStaticBitmap;
class wxStaticText;

namespace openui::wx::detail {

class ImageRegistry {
public:
    bool add(std::string_view source, const wxBitmap& bitmap);
    wxBitmap resolve(std::string_view source, wxWindow& window, int width, int height);
    void clear_cache();

private:
    std::unordered_map<std::string, wxBitmap> originals_;
    std::map<std::tuple<std::string, int, int, int>, wxBitmap> scaled_;
    std::size_t original_pixels_ = 0;
    std::size_t scaled_pixels_ = 0;
};

wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size);

struct MediaSpec {
    std::string source;
    wxString alt;
    wxString title;
    wxString subtitle;
    bool icon = false;
    bool horizontal = false;
    bool bold = false;
    int width = 160;
    int height = 120;
    bool operator==(const MediaSpec&) const = default;
};

class MediaControl final : public wxPanel {
public:
    explicit MediaControl(wxWindow* parent);
    bool update(const MediaSpec& spec, ImageRegistry& images);
    bool unavailable() const { return unavailable_; }

private:
    wxBoxSizer* layout_;
    wxStaticBitmap* bitmap_;
    wxStaticText* caption_;
    wxPanel* text_panel_;
    wxStaticText* title_;
    wxStaticText* subtitle_;
    std::optional<MediaSpec> spec_;
    bool unavailable_ = false;
};

class GalleryControl final : public wxPanel {
public:
    explicit GalleryControl(wxWindow* parent);
    bool update(const NativeRows& data, ImageRegistry& images);
    bool unavailable() const;

private:
    wxFlexGridSizer* layout_;
    NativeRows data_;
    std::vector<MediaControl*> entries_;
};

} // namespace openui::wx::detail
