#include "controls/media_controls.hpp"
#include "controls/gallery_preview.hpp"
#include "controls/plain_text.hpp"
#include "controls/relayout.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/artprov.h>
#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/timer.h>
#include <wx/toplevel.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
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

// Scales `original` to cover w by h device pixels and keeps the centre, as CSS object-fit:
// cover does.
wxBitmap cropped(const wxBitmap& original, int w, int h, double scale) {
    auto image = original.ConvertToImage();
    if (!image.IsOk()) return {};
    const double ratio = std::max(static_cast<double>(w) / original.GetWidth(),
                                  static_cast<double>(h) / original.GetHeight());
    const int fill_w = std::max(w, static_cast<int>(std::ceil(original.GetWidth() * ratio)));
    const int fill_h = std::max(h, static_cast<int>(std::ceil(original.GetHeight() * ratio)));
    image.Rescale(fill_w, fill_h, wxIMAGE_QUALITY_HIGH);
    image = image.GetSubImage(wxRect((fill_w - w) / 2, (fill_h - h) / 2, w, h));
    wxBitmap bitmap(image, wxBITMAP_SCREEN_DEPTH, scale);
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
    auto bitmap = cropped(found->second, w, h, scale);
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

wxBitmap ImageRegistry::cover_view(std::string_view source, const wxWindow& window, wxSize size) const {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end() || size.x <= 0 || size.y <= 0) return {};
    const double scale = std::clamp(window.GetContentScaleFactor(), 1.0, 4.0);
    return cropped(found->second, std::clamp(static_cast<int>(std::lround(size.x * scale)), 1, 2048),
                   std::clamp(static_cast<int>(std::lround(size.y * scale)), 1, 2048), scale);
}

const wxBitmap* ImageRegistry::original(std::string_view source) const {
    const auto found = originals_.find(std::string(source));
    return found == originals_.end() ? nullptr : &found->second;
}

std::optional<wxSize> ImageRegistry::natural_size(std::string_view source) const {
    const auto found = originals_.find(std::string(source));
    if (found == originals_.end()) return std::nullopt;
    return found->second.GetSize();
}

void ImageRegistry::clear_cache() {
    scaled_.clear();
    scaled_pixels_ = 0;
}

wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size) {
    return resolve_icon(name, category, size, calm_palette().ink);
}

wxBitmapBundle resolve_icon(const wxString& name, const wxString& category, int size, const wxColour& colour) {
    // Calm's own outline icons come first, so an icon looks the same on every desktop.
    if (auto drawn = vector_icon(name, size, colour); drawn.IsOk()) return drawn;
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

// The square a picture or icon sits in: plain, or upstream's tinted badge or avatar frame.
class MediaTile final : public DisplayPanel {
public:
    explicit MediaTile(wxWindow* parent) : DisplayPanel(parent) {
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    }

    void set_fill(std::optional<wxColour> fill) {
        if (fill_ == fill) return;
        fill_ = fill;
        Refresh();
    }

private:
    void paint() {
        wxPaintDC dc(this);
        if (!fill_) return;
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto size = GetClientSize();
        // Upstream rounds both by its medium radius.
        paint_rounded(*gc, {0, 0, double(size.x), double(size.y)}, FromDIP(8), *fill_);
    }

    std::optional<wxColour> fill_;
};

namespace {

// Upstream's ImageBlock: a 240-pixel band padded 16 by 20 and rounded by 14, its picture
// held to the band's height in a 4-pixel border rounded by 10. Narrower than 480 pixels, the
// picture alone spans the width at its own shape. Its Image keeps 3:2 and rounds by 8; the
// ImageTextLarge banner is 180 pixels tall.
constexpr int block_height = 240;
constexpr int block_narrow = 480;
constexpr int block_pad_y = 16;
constexpr int block_pad_x = 20;
constexpr int block_border = 4;
constexpr int block_radius = 14;
constexpr int block_picture_radius = 10;
constexpr int banner_height = 180;
constexpr int image_radius = 8;
// Upstream's loader: a 24-pixel ring, 3 pixels wide, turning once a second.
constexpr int loader_size = 24;
constexpr int loader_width = 3;

// The copy of an ImageBlock's picture behind it, as upstream's ::before layer: the picture at
// 150% of the band's width plus 40, centred, blurred by 12 pixels and at 20% strength. It is
// worked out at a quarter of the size, where a blur this wide loses nothing.
wxBitmap blurred_backdrop(const wxBitmap& original, wxSize size, double scale, double unit) {
    if (!original.IsOk() || size.x <= 0 || size.y <= 0) return {};
    constexpr int reduce = 4;
    const int w = std::max(1, static_cast<int>(std::lround(size.x * scale / reduce)));
    const int h = std::max(1, static_cast<int>(std::lround(size.y * scale / reduce)));
    const int margin = static_cast<int>(std::ceil(12 * unit * scale / reduce * 3));
    const double layer_w = 1.5 * (size.x + 40 * unit) * scale / reduce;
    const double layer_h = layer_w * original.GetHeight() / original.GetWidth();
    auto source = original.ConvertToImage();
    if (!source.IsOk()) return {};
    source.Rescale(std::max(1, static_cast<int>(std::lround(layer_w))), std::max(1, static_cast<int>(std::lround(layer_h))),
                   wxIMAGE_QUALITY_HIGH);
    wxImage canvas(w + 2 * margin, h + 2 * margin);
    canvas.InitAlpha();
    std::fill_n(canvas.GetAlpha(), canvas.GetWidth() * canvas.GetHeight(), 0);
    canvas.Paste(source, (canvas.GetWidth() - source.GetWidth()) / 2, (canvas.GetHeight() - source.GetHeight()) / 2);
    if (!source.HasAlpha()) {
        // Paste copies colour only; mark where the picture lies.
        const int left = (canvas.GetWidth() - source.GetWidth()) / 2, top = (canvas.GetHeight() - source.GetHeight()) / 2;
        for (int y = std::max(0, top); y < std::min(canvas.GetHeight(), top + source.GetHeight()); ++y) {
            for (int x = std::max(0, left); x < std::min(canvas.GetWidth(), left + source.GetWidth()); ++x) canvas.SetAlpha(x, y, 255);
        }
    }
    // Two box passes of radius 3 come close to the Gaussian CSS draws, deviation 12 / 4.
    canvas = canvas.Blur(3).Blur(3);
    canvas = canvas.GetSubImage({margin, margin, w, h});
    auto* alpha = canvas.GetAlpha();
    for (int i = 0; i < w * h; ++i) alpha[i] = static_cast<unsigned char>(alpha[i] / 5);
    canvas.Rescale(std::max(1, static_cast<int>(std::lround(size.x * scale))), std::max(1, static_cast<int>(std::lround(size.y * scale))),
                   wxIMAGE_QUALITY_BILINEAR);
    return wxBitmap(canvas, wxBITMAP_SCREEN_DEPTH, scale);
}

} // namespace

// Image, ImageBlock and ImageTextLarge's banner, as upstream draws them across the width they
// are given, with the alt text in place of a picture that is unavailable.
class PictureFrame final : public DisplayPanel {
public:
    explicit PictureFrame(wxWindow* parent) : DisplayPanel(parent), spinner_(this) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        fallback_ = new PlainText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
        fallback_->SetForegroundColour(calm_palette().sub);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->AddStretchSpacer();
        sizer->Add(fallback_, 0, wxEXPAND | wxALL, FromDIP(8));
        sizer->AddStretchSpacer();
        SetSizer(sizer);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
        Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
            fit();
            event.Skip();
        });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Refresh(false); });
    }

    // Returns whether the picture is available.
    bool update(const std::string& source, const wxString& name, PictureLook look, bool loading, ImageRegistry& images) {
        images_ = &images;
        const auto natural = images.natural_size(source);
        available_ = natural.has_value();
        loading_ = loading && !available_;
        if (source_ != source || look_ != look) {
            picture_ = backdrop_ = {};
            drawn_ = {};
        }
        natural_ = natural.value_or(wxSize{});
        source_ = source;
        look_ = look;
        fallback_->SetLabelText("Image unavailable: " + name);
        fallback_->Show(!available_ && !loading_);
        SetName(name);
        SetToolTip(name);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(GetHandle(), name);
#endif
        const bool spin = loading_ && look_ == PictureLook::block && motion_enabled();
        if (spin && !spinner_.IsRunning()) {
            spin_start_ = std::chrono::steady_clock::now();
            spinner_.Start(16);
        } else if (!spin) {
            spinner_.Stop();
        }
        fit();
        Layout();
        Refresh(false);
        return available_;
    }

    wxSize DoGetBestSize() const override {
        // A block asks for its full band, not the narrow layout.
        const int width = FromDIP(look_ == PictureLook::block ? block_narrow : 420);
        return {width, height_for(width)};
    }

private:
    bool narrow(int width) const { return look_ == PictureLook::block && width > 0 && width < FromDIP(block_narrow); }
    // A narrow block shows its picture at its own shape, once it has one.
    bool bare(int width) const { return narrow(width) && available_ && natural_.x > 0 && natural_.y > 0; }

    int height_for(int width) const {
        switch (look_) {
        case PictureLook::image: return std::max(1, static_cast<int>(std::lround(width * 2.0 / 3.0)));
        case PictureLook::block: {
            if (!bare(width)) return FromDIP(block_height);
            const int border = FromDIP(block_border);
            return static_cast<int>(std::lround(double(width - 2 * border) * natural_.y / natural_.x)) + 2 * border;
        }
        default: return FromDIP(banner_height);
        }
    }

    // The picture's border box within the frame.
    wxRect picture_box(wxSize size) const {
        if (look_ != PictureLook::block || bare(size.x)) return {{0, 0}, size};
        const int border = FromDIP(block_border);
        const int height = size.y - 2 * FromDIP(block_pad_y);
        const int room = size.x - 2 * FromDIP(block_pad_x);
        const int shaped = natural_.y > 0
            ? static_cast<int>(std::lround(double(height - 2 * border) * natural_.x / natural_.y)) + 2 * border : room;
        const int width = std::clamp(shaped, 1, std::max(1, room));
        return {(size.x - width) / 2, FromDIP(block_pad_y), width, height};
    }

    // Takes the height the width gives, and crops the picture to the size it is drawn at.
    void fit() {
        const auto size = GetClientSize();
        const wxSize minimum(FromDIP(120), height_for(size.x > 0 ? size.x : FromDIP(420)));
        if (GetMinSize() != minimum) {
            SetMinSize(minimum);
            request_relayout(*this);
        }
        if (!images_ || !available_ || size.x <= 0 || size.y <= 0 || drawn_ == size) return;
        drawn_ = size;
        const double scale = GetContentScaleFactor();
        auto box = picture_box(size);
        const int inset = look_ == PictureLook::block ? FromDIP(block_border) : 0;
        box.Deflate(inset);
        picture_ = images_->cover_view(source_, *this, box.GetSize());
        if (picture_.IsOk()) {
            const double radius = look_ == PictureLook::block
                ? (bare(size.x) ? block_radius : block_picture_radius) - block_border : image_radius;
            picture_ = round_corners(picture_, FromDIP(radius) * picture_.GetScaleFactor());
        }
        backdrop_ = {};
        if (look_ == PictureLook::block && !bare(size.x)) {
            if (const auto* original = images_->original(source_)) {
                backdrop_ = blurred_backdrop(*original, size, scale, FromDIP(10) / 10.0);
                if (backdrop_.IsOk()) backdrop_ = round_corners(backdrop_, FromDIP(block_radius) * backdrop_.GetScaleFactor());
            }
        }
        Refresh(false);
    }

    void paint() {
        wxPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->DisableOffset();
        const auto palette = calm_palette();
        const auto size = GetClientSize();
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(shown_background(*this)));
        gc->DrawRectangle(0, 0, size.x, size.y);
        const wxRect2DDouble all(0, 0, size.x, size.y);
        const double outer = FromDIP(look_ == PictureLook::block ? block_radius : image_radius);
        if (loading_) {
            if (look_ == PictureLook::block) paint_loader(*gc, size);
            else if (look_ == PictureLook::banner) paint_rounded(*gc, all, outer, palette.sunk);
            return;
        }
        if (!available_ || !picture_.IsOk()) {
            paint_rounded(*gc, all, outer, palette.sunk);
            return;
        }
        if (backdrop_.IsOk()) gc->DrawBitmap(backdrop_, 0, 0, size.x, size.y);
        const auto box = picture_box(size);
        const wxRect2DDouble border_box(box.x, box.y, box.width, box.height);
        if (look_ == PictureLook::banner) paint_rounded(*gc, border_box, outer, palette.sunk);
        if (look_ == PictureLook::image) paint_rounded(*gc, border_box, outer, palette.surface);
        if (look_ == PictureLook::block) {
            // A 4-pixel ring in the default border colour, over the backdrop.
            const double width = FromDIP(block_border);
            const double radius = FromDIP(bare(size.x) ? block_radius : block_picture_radius);
            auto ring = gc->CreatePath();
            ring.AddRoundedRectangle(box.x, box.y, box.width, box.height, radius);
            ring.AddRoundedRectangle(box.x + width, box.y + width, box.width - 2 * width, box.height - 2 * width, radius - width);
            gc->SetBrush(wxBrush(with_alpha(palette.ink, 0.06)));
            gc->FillPath(ring, wxODDEVEN_RULE);
            gc->DrawBitmap(picture_, box.x + width, box.y + width, box.width - 2 * width, box.height - 2 * width);
            return;
        }
        gc->DrawBitmap(picture_, box.x, box.y, box.width, box.height);
        if (look_ == PictureLook::image) {
            // Upstream's 1-pixel border, inside the picture's box.
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(wxPen(with_alpha(palette.ink, 0.06), 1));
            gc->DrawRoundedRectangle(box.x + 0.5, box.y + 0.5, box.width - 1, box.height - 1, outer - 0.5);
        }
    }

    void paint_loader(wxGraphicsContext& gc, wxSize size) const {
        const double turn = motion_enabled()
            ? std::fmod(std::chrono::duration<double>(std::chrono::steady_clock::now() - spin_start_).count(), 1.0) : 0.0;
        const double width = FromDIP(loader_width);
        const double radius = FromDIP(loader_size) / 2.0 - width / 2;
        const double cx = size.x / 2.0, cy = size.y / 2.0;
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        // Upstream's fixed colours: a grey ring with a blue top quarter.
        gc.SetPen(wxPen(wxColour(0xd1, 0xd5, 0xdb), static_cast<int>(width)));
        auto ring = gc.CreatePath();
        ring.AddCircle(cx, cy, radius);
        gc.StrokePath(ring);
        constexpr double pi = 3.14159265358979323846;
        const double start = -0.75 * pi + turn * 2 * pi;
        auto arc = gc.CreatePath();
        arc.AddArc(cx, cy, radius, start, start + 0.5 * pi, true);
        gc.SetPen(wxPen(wxColour(0x25, 0x63, 0xeb), static_cast<int>(width)));
        gc.StrokePath(arc);
    }

    PlainText* fallback_;
    wxTimer spinner_;
    std::chrono::steady_clock::time_point spin_start_;
    ImageRegistry* images_ = nullptr;
    std::string source_;
    PictureLook look_ = PictureLook::banner;
    wxSize natural_;
    wxSize drawn_;
    wxBitmap picture_;
    wxBitmap backdrop_;
    bool available_ = false;
    bool loading_ = false;
};

namespace {

// Upstream's IconTag colours: the badge's fill and its icon's.
Tone badge_tone(const wxString& variant) {
    const auto palette = calm_palette();
    if (variant == "inverted") return {palette.ink, palette.page};
    if (variant == "neutral") return {palette.tone("neutral").fill, palette.ink};
    return palette.tone(variant);
}

} // namespace

MediaControl::MediaControl(wxWindow* parent)
    : DisplayPanel(parent), layout_(new wxBoxSizer(wxVERTICAL)), tile_(new MediaTile(this)),
      frame_(new PictureFrame(this)), bitmap_(new wxStaticBitmap(tile_, wxID_ANY, wxBitmapBundle{})), caption_(new PlainText(this, wxID_ANY, {})),
      lines_(new TextLines(this)) {
    auto* centre = new wxBoxSizer(wxVERTICAL);
    centre->AddStretchSpacer();
    centre->Add(bitmap_, 0, wxALIGN_CENTER_HORIZONTAL);
    centre->AddStretchSpacer();
    tile_->SetSizer(centre);
    auto* media = new wxBoxSizer(wxVERTICAL);
    media->Add(tile_, 0, wxALIGN_CENTER_HORIZONTAL);
    media->Add(frame_, 0, wxEXPAND);
    frame_->Hide();
    media->Add(caption_, 0, wxEXPAND | wxTOP, FromDIP(3));
    // The picture, the gap upstream keeps before the text, and the text; update() sets how
    // they line up.
    layout_->Add(media, 0, wxALL, FromDIP(4));
    layout_->AddSpacer(0);
    layout_->Add(lines_, 0, wxEXPAND | wxALL, FromDIP(4));
    SetSizer(layout_);
}

void MediaControl::set_on_link(std::function<void(const std::string&)> on_link) {
    lines_->set_on_link(std::move(on_link));
}

bool MediaControl::update(const MediaSpec& spec, ImageRegistry& images) {
    if (spec_ == spec) return false;
    const auto name = wxString::FromUTF8(spec.source.data(), spec.source.size());
    const bool framed = !spec.badge.empty() || spec.avatar;
    const bool picture = spec.look != PictureLook::none;
    if (picture) {
        // Upstream's banner alt text defaults to its title.
        const auto title = wxString::FromUTF8(spec.title.data(), spec.title.size());
        const auto fallback = spec.look == PictureLook::banner && !title.empty() ? title : wxString("Image");
        const auto alt = spec.alt.empty() ? fallback : spec.alt;
        unavailable_ = !frame_->update(spec.source, alt, spec.look, spec.loading, images);
        bitmap_->SetBitmap(wxBitmapBundle{});
    } else if (!spec_ || spec_->look != PictureLook::none || spec_->source != spec.source || spec_->icon != spec.icon
               || spec_->badge != spec.badge || spec_->avatar != spec.avatar || (spec.icon && spec_->alt != spec.alt)
               || spec_->width != spec.width || spec_->height != spec.height) {
        wxBitmapBundle bundle;
        if (spec.icon) {
            const auto ink = spec.badge.empty() ? calm_palette().ink : badge_tone(spec.badge).ink;
            bundle = resolve_icon(name, spec.alt, spec.width, ink);
        } else if (spec.avatar) {
            // Upstream crops the picture to fill its square, as object-fit: cover.
            if (const auto picture = images.cover(spec.source, *this, spec.width, spec.height); picture.IsOk()) {
                bundle = wxBitmapBundle::FromBitmap(round_corners(picture, FromDIP(8) * picture.GetScaleFactor()));
            }
        } else if (const auto bitmap = images.resolve(spec.source, *this, spec.width, spec.height); bitmap.IsOk()) {
            bundle = wxBitmapBundle::FromBitmap(bitmap);
        }
        unavailable_ = !bundle.IsOk();
        if (unavailable_) bitmap_->SetBitmap(wxBitmapBundle{});
        else bitmap_->SetBitmap(bundle);
        bitmap_->Show(!unavailable_);
    }
    if (!spec.badge.empty()) tile_->set_fill(badge_tone(spec.badge).fill);
    else if (spec.avatar) tile_->set_fill(calm_palette().sunk);
    else tile_->set_fill(std::nullopt);
    tile_->Show(!picture);
    frame_->Show(picture);
    // A badge or avatar keeps its square while its picture is missing.
    tile_->SetMinSize(framed ? FromDIP(wxSize(spec.badge.empty() ? spec.width : spec.height, spec.height))
                             : wxDefaultSize);
    const auto alt = spec.icon ? (name.empty() ? wxString("Icon") : name)
                               : (spec.alt.empty() ? wxString("Image") : spec.alt);
    bitmap_->SetName(alt);
    bitmap_->SetToolTip(alt);
#if defined(__linux__) && defined(__WXGTK3__)
    if (!unavailable_) set_gtk_accessible_name(bitmap_->GetHandle(), alt);
#endif
    const auto caption = picture ? wxString{} : unavailable_ ? (spec.icon ? "Icon unavailable: " + alt
                                        : (spec.alt.empty() ? wxString("Image unavailable") : "Image unavailable: " + alt))
                                      : (spec.icon || framed ? wxString{} : spec.alt);
    set_label(*caption_, caption);
    lines_->update({.primary = spec.title, .secondary = spec.subtitle, .style = spec.text});
    lines_->Show(!spec.title.empty() || !spec.subtitle.empty());
    layout_->SetOrientation(spec.horizontal ? wxHORIZONTAL : wxVERTICAL);
    auto* media = layout_->GetItem(std::size_t{0});
    auto* gap = layout_->GetItem(std::size_t{1});
    auto* text = layout_->GetItem(std::size_t{2});
    if (framed) {
        // Upstream keeps 12 pixels between the picture and its text. Beside the text, a badge
        // sits at the top, 2 pixels down, and an avatar in the middle, its text 2 pixels down.
        const bool beside = spec.horizontal;
        media->SetFlag(beside ? (spec.avatar ? wxALIGN_CENTER_VERTICAL : wxALIGN_TOP | wxTOP) : 0);
        media->SetBorder(beside && !spec.avatar ? FromDIP(2) : 0);
        gap->AssignSpacer(FromDIP(wxSize(12, 12)));
        text->SetProportion(beside ? 1 : 0);
        text->SetFlag(beside ? (spec.avatar ? wxALIGN_CENTER_VERTICAL | wxTOP : wxALIGN_TOP) : wxEXPAND);
        text->SetBorder(beside && spec.avatar ? FromDIP(2) : 0);
    } else if (picture) {
        // The picture spans the width; upstream keeps 12 pixels between a banner and its
        // text, which line up with it.
        media->SetFlag(wxEXPAND);
        media->SetBorder(0);
        gap->AssignSpacer(spec.look == PictureLook::banner ? FromDIP(wxSize(12, 12)) : wxSize(0, 0));
        text->SetProportion(0);
        text->SetFlag(wxEXPAND);
        text->SetBorder(0);
    } else {
        media->SetFlag(wxALL);
        media->SetBorder(FromDIP(4));
        gap->AssignSpacer(wxSize(0, 0));
        text->SetProportion(0);
        text->SetFlag(wxEXPAND | wxALL);
        text->SetBorder(FromDIP(4));
    }
    spec_ = spec;
    tile_->Layout();
    InvalidateBestSize();
    Layout();
    return true;
}

namespace {

constexpr std::size_t grid_images = 5;
// Upstream's grid: an 8-pixel gap, at most 376 pixels tall, and narrow layouts in windows no
// wider than 768 pixels.
constexpr int grid_gap = 8;
constexpr int grid_cap = 376;
constexpr int narrow_window = 768;
constexpr int gallery_radius = 8;

// One tile's place in upstream's CSS grid for its image count.
struct GridCell {
    int row, column, rows, columns;
};

struct GridPlan {
    std::vector<double> fractions; // the column widths, as fr units
    int rows = 1;
    std::vector<GridCell> cells;
};

GridPlan grid_plan(std::size_t count, bool narrow) {
    switch (std::min(count, grid_images)) {
    case 0: return {};
    case 1: return {{1}, 1, {{0, 0, 1, 1}}};
    case 2: return {{1, 1}, 1, {{0, 0, 1, 1}, {0, 1, 1, 1}}};
    case 3:
        // A large image beside two, or above them in a narrow window.
        if (narrow) return {{1, 1}, 2, {{0, 0, 1, 2}, {1, 0, 1, 1}, {1, 1, 1, 1}}};
        return {{1, 1}, 2, {{0, 0, 2, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}}};
    case 4:
        // A large image beside a wide one over a pair.
        return {{1, 1, 1, 1}, 2, {{0, 0, 2, 2}, {0, 2, 1, 2}, {1, 2, 1, 1}, {1, 3, 1, 1}}};
    default:
        // A large image beside four, or a pair over three in a narrow window.
        if (narrow) {
            return {{1, 1, 1, 1, 1, 1}, 2,
                    {{0, 0, 1, 3}, {0, 3, 1, 3}, {1, 0, 1, 2}, {1, 2, 1, 2}, {1, 4, 1, 2}}};
        }
        return {{2, 1, 1}, 2, {{0, 0, 2, 1}, {0, 1, 1, 1}, {0, 2, 1, 1}, {1, 1, 1, 1}, {1, 2, 1, 1}}};
    }
}

enum Corner { top_left = 1, top_right = 2, bottom_left = 4, bottom_right = 8 };

// A rectangle with only the given corners rounded.
wxGraphicsPath corner_path(wxGraphicsContext& gc, double x, double y, double w, double h, double radius,
                           int corners) {
    const auto r = [&](int corner) { return corners & corner ? std::min({radius, w / 2, h / 2}) : 0.0; };
    auto path = gc.CreatePath();
    path.MoveToPoint(x + r(top_left), y);
    path.AddLineToPoint(x + w - r(top_right), y);
    if (r(top_right) > 0) path.AddArcToPoint(x + w, y, x + w, y + r(top_right), r(top_right));
    path.AddLineToPoint(x + w, y + h - r(bottom_right));
    if (r(bottom_right) > 0) path.AddArcToPoint(x + w, y + h, x + w - r(bottom_right), y + h, r(bottom_right));
    path.AddLineToPoint(x + r(bottom_left), y + h);
    if (r(bottom_left) > 0) path.AddArcToPoint(x, y + h, x, y + h - r(bottom_left), r(bottom_left));
    path.AddLineToPoint(x, y + r(top_left));
    if (r(top_left) > 0) path.AddArcToPoint(x, y, x + r(top_left), y, r(top_left));
    path.CloseSubpath();
    return path;
}

} // namespace

// One gallery tile: a button showing its picture cropped to fill it, as upstream's
// object-fit: cover, zoomed a little under the pointer as upstream's scale(1.05). Only the
// gallery's outer corners are rounded. An unapproved source shows a recessed tile with its
// alt text.
class GalleryTile final : public ClickSurface {
public:
    explicit GalleryTile(wxWindow* parent) : ClickSurface(parent) {
        fallback_ = new PlainText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
        fallback_->SetForegroundColour(calm_palette().sub);
        fallback_->Hide();
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->AddStretchSpacer();
        sizer->Add(fallback_, 0, wxEXPAND | wxALL, FromDIP(8));
        sizer->AddStretchSpacer();
        SetSizer(sizer);
        adopt(*fallback_);
        Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
            crop();
            wrap_fallback();
            event.Skip();
        });
    }

    bool update(const std::string& source, const wxString& name, ImageRegistry& images) {
        images_ = &images;
        const bool available = images.natural_size(source).has_value();
        if (source_ == source && name_ == name && available_ == available) return false;
        source_ = source;
        name_ = name;
        available_ = available;
        fallback_->Show(!available);
        wrap_fallback();
        SetName(name);
        SetToolTip(name);
        set_action(true, true, name);
        picture_ = {};
        crop();
        Layout();
        return true;
    }

    void set_corners(int corners) {
        if (corners_ == corners) return;
        corners_ = corners;
        Refresh(false);
    }

    bool unavailable() const { return !available_; }

private:
    // Wrapping writes line breaks into the label, so each width starts again from the text.
    void wrap_fallback() {
        if (!fallback_->IsShown()) return;
        fallback_->SetLabelText("Image unavailable: " + name_);
        fallback_->Wrap(std::max(1, GetClientSize().x - FromDIP(16)));
    }

protected:
    void paint(wxGraphicsContext& gc, const CalmPalette& palette) override {
        const auto size = GetClientSize();
        const double w = size.x;
        const double h = size.y;
        const double radius = FromDIP(gallery_radius);
        const auto shape = corner_path(gc, 0, 0, w, h, radius, corners_);
        if (!picture_.IsOk()) {
            gc.SetPen(*wxTRANSPARENT_PEN);
            gc.SetBrush(wxBrush(palette.sunk));
            gc.FillPath(shape);
        } else {
            const double zoom = hovered() ? 0.05 : 0.0;
            gc.DrawBitmap(picture_, -w * zoom / 2, -h * zoom / 2, w * (1 + zoom), h * (1 + zoom));
            // Round the outer corners by painting the gallery's background back over them.
            auto corners = gc.CreatePath();
            corners.AddRectangle(0, 0, w, h);
            corners.AddPath(shape);
            gc.SetPen(*wxTRANSPARENT_PEN);
            gc.SetBrush(wxBrush(GetParent()->GetBackgroundColour()));
            gc.FillPath(corners, wxODDEVEN_RULE);
        }
        if (focused()) {
            const double ring = std::max(1.0, std::round(2 * GetDPIScaleFactor()));
            gc.SetBrush(*wxTRANSPARENT_BRUSH);
            gc.SetPen(wxPen(palette.accent, static_cast<int>(ring)));
            gc.StrokePath(corner_path(gc, ring / 2, ring / 2, w - ring, h - ring, radius - ring / 2, corners_));
        }
    }

private:
    void crop() {
        const auto size = GetClientSize();
        if (!images_ || !available_ || size.x <= 0 || size.y <= 0) return;
        if (picture_.IsOk() && picture_.GetLogicalSize() == size) return;
        picture_ = images_->cover_view(source_, *this, size);
        Refresh(false);
    }

    PlainText* fallback_;
    ImageRegistry* images_ = nullptr;
    std::string source_;
    wxString name_;
    wxBitmap picture_;
    bool available_ = false;
    int corners_ = 0;
};

struct GalleryControl::Placement {
    std::vector<wxRect> tiles;
    std::vector<int> corners;
    int height = 0;
};

GalleryControl::GalleryControl(wxWindow* parent) : DisplayPanel(parent) {
    // Tiles round the gallery's corners against this colour.
    SetBackgroundColour(parent->GetBackgroundColour());
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        arrange();
        event.Skip();
    });
}

GalleryControl::Placement GalleryControl::place(int width) const {
    Placement placement;
    const auto* top = wxGetTopLevelParent(const_cast<GalleryControl*>(this));
    const bool narrow = top && top->GetClientSize().x > 0 && top->GetClientSize().x <= FromDIP(narrow_window);
    const auto plan = grid_plan(data_.size(), narrow);
    if (plan.cells.empty() || width <= 0) return placement;
    const double gap = FromDIP(grid_gap);
    const auto columns = static_cast<int>(plan.fractions.size());
    const double total = std::accumulate(plan.fractions.begin(), plan.fractions.end(), 0.0);
    const double share = std::max(0.0, width - gap * (columns - 1)) / total;
    std::vector<double> lefts{0};
    for (int column = 0; column < columns; ++column) {
        lefts.push_back(lefts.back() + plan.fractions[static_cast<std::size_t>(column)] * share + gap);
    }
    const auto left = [&](int column) { return lefts[static_cast<std::size_t>(column)]; };
    const auto right = [&](int column) { return left(column) - gap; };
    // Rows share one height, as upstream's 1fr rows, enough for every picture at its own
    // shape across its tile; a missing picture counts as 4:3.
    double row = 0;
    for (std::size_t index = 0; index < plan.cells.size(); ++index) {
        const auto& cell = plan.cells[index];
        const auto natural = images_ ? images_->natural_size(data_[index][0].text.utf8_string()) : std::nullopt;
        const double aspect = natural ? static_cast<double>(natural->y) / natural->x : 0.75;
        const double tile_width = right(cell.column + cell.columns) - left(cell.column);
        row = std::max(row, (tile_width * aspect - gap * (cell.rows - 1)) / cell.rows);
    }
    const double cap = FromDIP(grid_cap);
    if (row * plan.rows + gap * (plan.rows - 1) > cap) row = (cap - gap * (plan.rows - 1)) / plan.rows;
    row = std::max(row, 1.0);
    const auto top_of = [&](int r) { return r * (row + gap); };
    for (const auto& cell : plan.cells) {
        const int x0 = static_cast<int>(std::lround(left(cell.column)));
        const int x1 = static_cast<int>(std::lround(right(cell.column + cell.columns)));
        const int y0 = static_cast<int>(std::lround(top_of(cell.row)));
        const int y1 = static_cast<int>(std::lround(top_of(cell.row + cell.rows) - gap));
        placement.tiles.emplace_back(x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0));
        const bool first_row = cell.row == 0;
        const bool last_row = cell.row + cell.rows == plan.rows;
        const bool first_column = cell.column == 0;
        const bool last_column = cell.column + cell.columns == columns;
        placement.corners.push_back((first_row && first_column ? top_left : 0)
                                    | (first_row && last_column ? top_right : 0)
                                    | (last_row && first_column ? bottom_left : 0)
                                    | (last_row && last_column ? bottom_right : 0));
    }
    placement.height = static_cast<int>(std::lround(top_of(plan.rows) - gap));
    return placement;
}

wxSize GalleryControl::DoGetBestSize() const {
    const int width = FromDIP(440);
    return {width, std::max(1, place(width).height)};
}

bool GalleryControl::update(const NativeRows& data, ImageRegistry& images) {
    images_ = &images;
    if (data_ == data) return false;
    const auto count = std::min(data.size(), grid_images);
    // The button sits on the last tile, so it goes before the tiles change.
    if (data.size() <= grid_images && show_all_) {
        show_all_->Destroy();
        show_all_ = nullptr;
    }
    while (entries_.size() > count) {
        auto* entry = entries_.back();
        entries_.pop_back();
        entry->Hide();
        entry->Destroy();
    }
    while (entries_.size() < count) {
        auto* entry = new GalleryTile(this);
        const auto index = entries_.size();
        entries_.push_back(entry);
        entry->set_on_click([this, index] { CallAfter([this, index] { open_preview(index); }); });
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& alt = data[i][1].text;
        // Upstream's alt text for an image without one.
        entries_[i]->update(data[i][0].text.utf8_string(),
                            alt.empty() ? wxString::Format("Gallery image %zu", i + 1) : alt, images);
    }
    if (data.size() > grid_images) {
        if (!show_all_) {
            // Upstream's small primary button, 5 pixels in from the gallery's bottom-right corner.
            show_all_ = new wxButton(entries_.back(), wxID_ANY, "Show All");
            style_button(*show_all_, 1 << 3);
            show_all_->SetName("Show all images");
            show_all_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_preview(0); });
        }
        const auto label = wxString::Format("Show all %zu images", data.size());
        show_all_->SetToolTip(label);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(show_all_->GetHandle(), label);
#endif
    }
    data_ = data;
    InvalidateBestSize();
    arrange();
    return true;
}

void GalleryControl::arrange() {
    const int width = GetClientSize().x;
    const auto placement = place(width > 0 ? width : FromDIP(440));
    if (width > 0) {
        for (std::size_t i = 0; i < entries_.size() && i < placement.tiles.size(); ++i) {
            entries_[i]->SetSize(placement.tiles[i]);
            entries_[i]->set_corners(placement.corners[i]);
        }
        if (show_all_ && !entries_.empty()) {
            const auto tile = entries_.back()->GetClientSize();
            const auto button = show_all_->GetBestSize();
            const int inset = FromDIP(5);
            show_all_->SetSize(tile.x - button.x - inset, tile.y - button.y - inset, button.x, button.y);
        }
    }
    // The gallery takes the height its width gives, and can narrow with its panel.
    const wxSize minimum(FromDIP(220), std::max(1, placement.height));
    if (GetMinSize() != minimum) {
        SetMinSize(minimum);
        request_relayout(*this);
    }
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
