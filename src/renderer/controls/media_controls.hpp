#pragma once

#include "controls/display_panel.hpp"

#include "controls/data_table.hpp"
#include "controls/text_lines.hpp"

#include <wx/bitmap.h>
#include <wx/bmpbndl.h>
#include <wx/panel.h>

#include "controls/surface.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>

class wxBoxSizer;
class wxButton;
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
    // Crops an approved image to fill `size` pixels of `window` without keeping it, for views
    // that follow their window's size, such as gallery tiles and banners.
    wxBitmap cover_view(std::string_view source, const wxWindow& window, wxSize size) const;
    // An approved image's own size, for layouts that follow its shape.
    std::optional<wxSize> natural_size(std::string_view source) const;
    // An approved image as it was registered, or null.
    const wxBitmap* original(std::string_view source) const;
    void clear_cache();

private:
    std::unordered_map<std::string, wxBitmap> originals_;
    std::map<std::tuple<std::string, int, int, int, bool>, wxBitmap> scaled_;
    std::size_t original_pixels_ = 0;
    std::size_t scaled_pixels_ = 0;
};

// An icon by name, drawn in `colour`, or the category's stock icon.
wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size, const wxColour& colour);
// The same, in the theme's ink.
wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size);

// How a picture spans the width it is given: upstream's Image at 3:2, its ImageBlock band, or
// ImageTextLarge's 180-pixel banner.
enum class PictureLook { none, image, block, banner };

struct MediaSpec {
    std::string source;
    wxString alt;
    std::string title;    // inline Markdown
    std::string subtitle; // inline Markdown
    bool icon = false;
    bool horizontal = false;
    // IconText's badge tone: neutral, info, success, warning, danger or inverted. Upstream
    // draws the icon on a tinted, rounded square of `height` pixels.
    wxString badge;
    // ImageText's picture, cropped to fill its square and rounded, as upstream's avatar.
    bool avatar = false;
    // Image, ImageBlock and ImageTextLarge's banner draw their picture across the full width.
    PictureLook look = PictureLook::none;
    // The source is still being streamed, so upstream's loading state shows, not a fallback.
    bool loading = false;
    TextLinesStyle text;
    int width = 160;
    int height = 120;
    bool operator==(const MediaSpec&) const = default;
};

class MediaTile;
class PictureFrame;

// Upstream's Image, ImageBlock, Icon, IconText, ImageText and ImageTextLarge: a picture or
// icon, and for the last three a title and subtitle beside or below it.
class MediaControl final : public DisplayPanel {
public:
    explicit MediaControl(wxWindow* parent);
    bool update(const MediaSpec& spec, ImageRegistry& images);
    bool unavailable() const { return unavailable_; }
    void set_on_link(std::function<void(const std::string&)> on_link);

private:
    wxBoxSizer* layout_;
    MediaTile* tile_;
    PictureFrame* frame_;
    wxStaticBitmap* bitmap_;
    wxStaticText* caption_;
    TextLines* lines_;
    std::optional<MediaSpec> spec_;
    bool unavailable_ = false;
};

class GalleryTile;

// ImageGallery: up to five tiles in upstream's grid for that count, the first image largest,
// filling the width it is given. Rows follow the pictures' shapes up to upstream's 376-pixel
// cap, and windows no wider than 768 pixels take upstream's narrow layouts. Each tile is a
// button that opens a preview of every image there, and past five images a Show All button
// sits in the bottom-right corner.
class GalleryControl final : public DisplayPanel {
public:
    explicit GalleryControl(wxWindow* parent);
    bool update(const NativeRows& data, ImageRegistry& images);
    bool unavailable() const;
    // Opens the modal preview at `index` and returns once it closes.
    void open_preview(std::size_t index);

protected:
    wxSize DoGetBestSize() const override;

private:
    struct Placement;
    Placement place(int width) const;
    void arrange();

    wxButton* show_all_ = nullptr;
    NativeRows data_;
    ImageRegistry* images_ = nullptr;
    std::vector<GalleryTile*> entries_;
};

} // namespace openui::wx::detail
