#include "controls/media_controls.hpp"
#include "controls/gallery_preview.hpp"
#include "controls/plain_text.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/artprov.h>
#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/gbsizer.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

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

namespace {

struct Target {
    int width;
    int height;
    double scale;
};

Target target(const wxBitmap& original, wxWindow& window, int width, int height) {
    const double scale = std::clamp(window.GetContentScaleFactor(), 1.0, 4.0);
    const auto limit_width = std::clamp(static_cast<int>(window.FromDIP(width) * scale), 1, 2048);
    const auto limit_height = std::clamp(static_cast<int>(window.FromDIP(height) * scale), 1, 2048);
    const double ratio = std::min({1.0, static_cast<double>(limit_width) / original.GetWidth(),
                                  static_cast<double>(limit_height) / original.GetHeight()});
    return {std::max(1, static_cast<int>(std::lround(original.GetWidth() * ratio))),
            std::max(1, static_cast<int>(std::lround(original.GetHeight() * ratio))), scale};
}

wxBitmap scaled(const wxBitmap& original, const Target& size) {
    auto image = original.ConvertToImage();
    if (!image.IsOk()) return {};
    if (size.width != original.GetWidth() || size.height != original.GetHeight()) {
        image.Rescale(size.width, size.height, wxIMAGE_QUALITY_HIGH);
    }
    wxBitmap bitmap(image, wxBITMAP_SCREEN_DEPTH, size.scale);
    return bitmap.IsOk() ? bitmap : wxBitmap{};
}

} // namespace

wxBitmap ImageRegistry::resolve(std::string_view source, wxWindow& window, int width, int height) {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end()) return {};
    const auto size = target(found->second, window, width, height);
    const auto key = std::make_tuple(found->first, size.width, size.height, static_cast<int>(size.scale * 100), false);
    if (const auto cached = scaled_.find(key); cached != scaled_.end()) return cached->second;
    const auto count = static_cast<std::size_t>(size.width) * size.height;
    if (scaled_.size() >= max_scaled_entries || scaled_pixels_ + count > max_scaled_pixels) return {};
    auto bitmap = scaled(found->second, size);
    if (!bitmap.IsOk()) return {};
    scaled_.emplace(key, bitmap);
    scaled_pixels_ += count;
    return bitmap;
}

wxBitmap ImageRegistry::cover(std::string_view source, wxWindow& window, int width, int height) {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end()) return {};
    const double scale = std::clamp(window.GetContentScaleFactor(), 1.0, 4.0);
    const auto w = std::clamp(static_cast<int>(window.FromDIP(width) * scale), 1, 2048);
    const auto h = std::clamp(static_cast<int>(window.FromDIP(height) * scale), 1, 2048);
    const auto key = std::make_tuple(found->first, w, h, static_cast<int>(scale * 100), true);
    if (const auto cached = scaled_.find(key); cached != scaled_.end()) return cached->second;
    const auto count = static_cast<std::size_t>(w) * h;
    if (scaled_.size() >= max_scaled_entries || scaled_pixels_ + count > max_scaled_pixels) return {};
    const auto& original = found->second;
    auto image = original.ConvertToImage();
    if (!image.IsOk()) return {};
    const double ratio = std::max(static_cast<double>(w) / original.GetWidth(),
                                  static_cast<double>(h) / original.GetHeight());
    const int fill_w = std::max(w, static_cast<int>(std::ceil(original.GetWidth() * ratio)));
    const int fill_h = std::max(h, static_cast<int>(std::ceil(original.GetHeight() * ratio)));
    image.Rescale(fill_w, fill_h, wxIMAGE_QUALITY_HIGH);
    image = image.GetSubImage(wxRect((fill_w - w) / 2, (fill_h - h) / 2, w, h));
    wxBitmap bitmap(image, wxBITMAP_SCREEN_DEPTH, scale);
    if (!bitmap.IsOk()) return {};
    scaled_.emplace(key, bitmap);
    scaled_pixels_ += count;
    return bitmap;
}

wxBitmap ImageRegistry::render(std::string_view source, wxWindow& window, int width, int height) const {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end()) return {};
    return scaled(found->second, target(found->second, window, width, height));
}

void ImageRegistry::clear_cache() {
    scaled_.clear();
    scaled_pixels_ = 0;
}

wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size) {
    // Calm's own outline icons come first, so an icon looks the same on every desktop.
    if (auto drawn = vector_icon(name, size, calm_palette().ink); drawn.IsOk()) return drawn;
    // Then only built-in wx art identifiers are used. The model's text is never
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
    : DisplayPanel(parent), layout_(new wxBoxSizer(wxVERTICAL)),
      bitmap_(new wxStaticBitmap(this, wxID_ANY, wxBitmapBundle{})),
      caption_(new PlainText(this, wxID_ANY, {})),
      text_panel_(new DisplayPanel(this)), title_(new PlainText(text_panel_, wxID_ANY, {})),
      subtitle_(new PlainText(text_panel_, wxID_ANY, {})) {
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

namespace {

constexpr std::size_t grid_images = 5;

// Where each tile sits for a gallery of `count` images, following upstream's layouts: one
// wide image, a pair, a large image beside two, a large image beside a wide one and a pair,
// or a large image beside four.
struct Tile {
    int row, column, rows, columns, width, height;
};

std::vector<Tile> tiles_for(std::size_t count) {
    switch (std::min(count, grid_images)) {
    case 0: return {};
    // Spans include the 8-pixel gap, so every edge of the grid lines up.
    case 1: return {{0, 0, 1, 1, 440, 248}};
    case 2: return {{0, 0, 1, 1, 260, 180}, {0, 1, 1, 1, 260, 180}};
    case 3: return {{0, 0, 2, 1, 300, 228}, {0, 1, 1, 1, 220, 110}, {1, 1, 1, 1, 220, 110}};
    case 4:
        return {{0, 0, 2, 1, 260, 228}, {0, 1, 1, 2, 260, 110}, {1, 1, 1, 1, 126, 110}, {1, 2, 1, 1, 126, 110}};
    default:
        return {{0, 0, 2, 1, 260, 228}, {0, 1, 1, 1, 126, 110}, {0, 2, 1, 1, 126, 110},
                {1, 1, 1, 1, 126, 110}, {1, 2, 1, 1, 126, 110}};
    }
}

template <typename Handler>
void bind_click(wxWindow& window, const Handler& handler) {
    window.SetCursor(wxCursor(wxCURSOR_HAND));
    window.Bind(wxEVT_LEFT_UP, handler);
    for (auto* child : window.GetChildren()) bind_click(*child, handler);
}

} // namespace

// One gallery tile: the picture fills the tile with rounded corners, and brightens slightly
// under the pointer. An unapproved source shows a recessed tile with its alt text.
class GalleryTile final : public DisplayPanel {
public:
    explicit GalleryTile(wxWindow* parent) : DisplayPanel(parent) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        unavailable_label_ = new PlainText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                              wxALIGN_CENTRE_HORIZONTAL);
        unavailable_label_->SetForegroundColour(calm_palette().sub);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->AddStretchSpacer();
        sizer->Add(unavailable_label_, 0, wxEXPAND | wxALL, FromDIP(8));
        sizer->AddStretchSpacer();
        SetSizer(sizer);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { hover(true); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& event) {
            // Leaving onto the fallback label still counts as over the tile.
            if (!GetClientRect().Contains(event.GetPosition())) hover(false);
        });
    }

    bool update(const MediaSpec& spec, ImageRegistry& images) {
        if (spec_ == spec) return false;
        const auto size = FromDIP(wxSize(spec.width, spec.height));
        SetMinSize(size);
        SetSize(size);
        const auto picture = images.cover(spec.source, *this, spec.width, spec.height);
        picture_ = picture.IsOk() ? round_corners(picture, FromDIP(8) * picture.GetScaleFactor()) : wxBitmap{};
        const auto name = spec.alt.empty() ? wxString("Image") : spec.alt;
        unavailable_label_->SetLabelText("Image unavailable: " + name);
        unavailable_label_->Wrap(size.x - FromDIP(16));
        unavailable_label_->Show(!picture_.IsOk());
        SetName(name);
        SetToolTip(name);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(GetHandle(), name);
#endif
        spec_ = spec;
        Layout();
        Refresh();
        return true;
    }

    bool unavailable() const { return !picture_.IsOk(); }

private:
    void hover(bool on) {
        if (hover_ == on) return;
        hover_ = on;
        Refresh();
    }

    void paint() {
        wxPaintDC dc(this);
        const auto palette = calm_palette();
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto size = GetClientSize();
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(GetParent()->GetBackgroundColour()));
        gc->DrawRectangle(0, 0, size.x, size.y);
        const double radius = FromDIP(8);
        const wxRect2DDouble all(0, 0, size.x, size.y);
        if (!picture_.IsOk()) {
            paint_rounded(*gc, all, radius, palette.sunk);
            return;
        }
        gc->DrawBitmap(picture_, 0, 0, size.x, size.y);
        if (hover_) paint_rounded(*gc, all, radius, with_alpha(*wxWHITE, 0.10));
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(wxPen(with_alpha(palette.line, 0.5), 1));
        gc->DrawRoundedRectangle(0.5, 0.5, size.x - 1, size.y - 1, radius);
    }

    wxStaticText* unavailable_label_;
    wxBitmap picture_;
    std::optional<MediaSpec> spec_;
    bool hover_ = false;
};

GalleryControl::GalleryControl(wxWindow* parent)
    : DisplayPanel(parent), layout_(new wxGridBagSizer(FromDIP(8), FromDIP(8))),
      show_all_(new wxButton(this, wxID_ANY, "View larger")) {
    // Tiles round their corners against this colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    show_all_->SetName("Show all images");
    show_all_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_preview(0); });
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(layout_, 0);
    outer->Add(show_all_, 0, wxTOP, FromDIP(10));
    SetSizer(outer);
}

bool GalleryControl::update(const NativeRows& data, ImageRegistry& images) {
    images_ = &images;
    if (data_ == data) return false;
    const auto tiles = tiles_for(data.size());
    while (entries_.size() > tiles.size()) {
        auto* entry = entries_.back();
        entries_.pop_back();
        layout_->Detach(entry);
        entry->Hide();
        entry->Destroy();
    }
    while (entries_.size() < tiles.size()) {
        auto* entry = new GalleryTile(this);
        const auto index = entries_.size();
        entries_.push_back(entry);
        bind_click(*entry, [this, index](wxMouseEvent&) { CallAfter([this, index] { open_preview(index); }); });
    }
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const auto& row = data[i];
        MediaSpec spec;
        spec.source = row[0].text.utf8_string();
        spec.alt = row[1].text;
        spec.width = tiles[i].width;
        spec.height = tiles[i].height;
        entries_[i]->update(spec, images);
    }
    data_ = data;
    arrange();
    return true;
}

void GalleryControl::arrange() {
    const auto tiles = tiles_for(data_.size());
    for (auto* entry : entries_) layout_->Detach(entry);
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        layout_->Add(entries_[i], wxGBPosition(tiles[i].row, tiles[i].column),
                     wxGBSpan(tiles[i].rows, tiles[i].columns));
    }
    show_all_->SetLabel(data_.size() > grid_images ? wxString::Format("Show all %zu images", data_.size())
                                                   : wxString("View larger"));
    show_all_->Show(!data_.empty());
    InvalidateBestSize();
    Layout();
}

void GalleryControl::open_preview(std::size_t index) {
    if (!images_ || index >= data_.size()) return;
    std::vector<GalleryImage> images;
    images.reserve(data_.size());
    for (const auto& row : data_) {
        const auto source = row[0].text.utf8_string();
        images.push_back({images_->render(source, *this, 640, 420), images_->cover(source, *this, 96, 64),
                          row[1].text, row[2].text});
    }
    GalleryPreview preview(wxGetTopLevelParent(this), std::move(images), index);
    preview.ShowModal();
}

bool GalleryControl::unavailable() const {
    return std::any_of(entries_.begin(), entries_.end(), [](const auto* entry) { return entry->unavailable(); });
}

} // namespace openui::wx::detail
