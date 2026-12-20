#pragma once

#include "controls/display_panel.hpp"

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
class wxButton;
class wxGridBagSizer;
class wxStaticBitmap;
class wxStaticText;

namespace openui::wx::detail {

class ImageRegistry {
public:
    bool add(std::string_view source, const wxBitmap& bitmap);
    wxBitmap resolve(std::string_view source, wxWindow& window, int width, int height);
    // Scales and centre-crops an approved image to fill exactly width by height, as CSS
    // object-fit: cover does for upstream's gallery tiles.
    wxBitmap cover(std::string_view source, wxWindow& window, int width, int height);
    // Scales an approved image without keeping it, for short-lived views such as a preview.
    wxBitmap render(std::string_view source, wxWindow& window, int width, int height) const;
    void clear_cache();

private:
    std::unordered_map<std::string, wxBitmap> originals_;
    std::map<std::tuple<std::string, int, int, int, bool>, wxBitmap> scaled_;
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

class MediaControl final : public DisplayPanel {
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

class GalleryTile;

// ImageGallery: up to five tiles in upstream's layout for that count, the first image
// largest. Clicking a tile, or the button below, opens a preview of every image.
class GalleryControl final : public DisplayPanel {
public:
    explicit GalleryControl(wxWindow* parent);
    bool update(const NativeRows& data, ImageRegistry& images);
    bool unavailable() const;
    // Opens the modal preview at `index` and returns once it closes.
    void open_preview(std::size_t index);

private:
    void arrange();

    wxGridBagSizer* layout_;
    wxButton* show_all_;
    NativeRows data_;
    ImageRegistry* images_ = nullptr;
    std::vector<GalleryTile*> entries_;
};

} // namespace openui::wx::detail
