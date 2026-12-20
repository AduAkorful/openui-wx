#include "controls/gallery_preview.hpp"

#include "controls/plain_text.hpp"
#include "theme/calm_theme.hpp"

#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace openui::wx::detail {

wxBitmap round_corners(const wxBitmap& bitmap, double radius) {
    auto image = bitmap.ConvertToImage();
    if (!image.IsOk()) return bitmap;
    if (!image.HasAlpha()) image.InitAlpha();
    const int w = image.GetWidth(), h = image.GetHeight();
    const double r = std::min({radius, w / 2.0, h / 2.0});
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const double cx = x + 0.5 < r ? r : (x + 0.5 > w - r ? w - r : x + 0.5);
            const double cy = y + 0.5 < r ? r : (y + 0.5 > h - r ? h - r : y + 0.5);
            const double distance = std::hypot(x + 0.5 - cx, y + 0.5 - cy);
            const double coverage = std::clamp(r - distance + 0.5, 0.0, 1.0);
            if (coverage < 1.0) image.SetAlpha(x, y, static_cast<unsigned char>(image.GetAlpha(x, y) * coverage));
        }
    }
    return wxBitmap(image, wxBITMAP_SCREEN_DEPTH, bitmap.GetScaleFactor());
}

namespace {

// A thumbnail in the strip, ringed in the accent colour while it is the one shown.
class Thumbnail final : public wxWindow {
public:
    Thumbnail(wxWindow* parent, const wxBitmap& picture, const wxString& name)
        : wxWindow(parent, wxID_ANY), picture_(picture) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        const auto inset = FromDIP(3);
        const auto size = picture_.IsOk() ? picture_.GetLogicalSize() : FromDIP(wxSize(96, 64));
        SetMinSize(size + wxSize(2 * inset, 2 * inset));
        SetToolTip(name);
        SetName(name);
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    }

    void set_selected(bool selected) {
        if (selected_ == selected) return;
        selected_ = selected;
        Refresh();
    }

private:
    void paint() {
        wxPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto palette = calm_palette();
        const auto size = GetClientSize();
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(GetParent()->GetBackgroundColour()));
        gc->DrawRectangle(0, 0, size.x, size.y);
        const auto inset = FromDIP(3);
        const wxRect2DDouble inner(inset, inset, size.x - 2 * inset, size.y - 2 * inset);
        if (picture_.IsOk()) {
            gc->DrawBitmap(picture_, inner.m_x, inner.m_y, inner.m_width, inner.m_height);
        } else {
            paint_rounded(*gc, inner, FromDIP(6), palette.sunk);
        }
        if (!selected_) {
            // Unselected thumbnails sit back slightly, so the ring is not the only cue.
            paint_rounded(*gc, inner, FromDIP(6), with_alpha(GetParent()->GetBackgroundColour(), 0.35));
            return;
        }
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(wxPen(palette.accent, FromDIP(2)));
        gc->DrawRoundedRectangle(FromDIP(1), FromDIP(1), size.x - FromDIP(2), size.y - FromDIP(2), FromDIP(8));
    }

    wxBitmap picture_;
    bool selected_ = false;
};

} // namespace

GalleryPreview::GalleryPreview(wxWindow* parent, std::vector<GalleryImage> images, std::size_t selected)
    : wxDialog(parent, wxID_ANY, "Image gallery", wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      images_(std::move(images)) {
    SetName("openui-gallery-preview");
    auto* layout = new wxBoxSizer(wxVERTICAL);

    picture_ = new wxStaticBitmap(this, wxID_ANY, wxBitmapBundle{});
    picture_->SetName("Preview image");
    unavailable_ = new PlainText(this, wxID_ANY, {});
    auto* stage = new wxBoxSizer(wxVERTICAL);
    stage->Add(picture_, 0, wxALIGN_CENTER);
    stage->Add(unavailable_, 0, wxALIGN_CENTER);
    stage->SetMinSize(FromDIP(wxSize(480, 320)));
    layout->Add(stage, 1, wxEXPAND | wxALL, FromDIP(16));

    caption_ = new PlainText(this, wxID_ANY, {});
    caption_->SetFont(caption_->GetFont().Bold());
    details_ = new PlainText(this, wxID_ANY, {});
    details_->SetForegroundColour(calm_palette().sub);
    layout->Add(caption_, 0, wxLEFT | wxRIGHT, FromDIP(16));
    layout->Add(details_, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(16) / 4);

    strip_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL);
    strip_->SetName("Thumbnails");
    // Thumbnails paint their corners in this colour, so it must be the one GTK draws.
    strip_->SetBackgroundColour(GetBackgroundColour());
    auto* thumbs = new wxBoxSizer(wxHORIZONTAL);
    for (std::size_t i = 0; i < images_.size(); ++i) {
        const auto& image = images_[i];
        const auto thumbnail = image.thumbnail.IsOk()
                                   ? round_corners(image.thumbnail, FromDIP(6) * image.thumbnail.GetScaleFactor())
                                   : wxBitmap{};
        auto* frame = new Thumbnail(strip_, thumbnail,
                                    image.alt.empty() ? wxString::Format("Image %zu", i + 1) : image.alt);
        frame->Bind(wxEVT_LEFT_UP, [this, i](wxMouseEvent&) { select(i); });
        thumbs->Add(frame, 0, wxRIGHT, FromDIP(4));
        frames_.push_back(frame);
    }
    strip_->SetSizer(thumbs);
    strip_->SetScrollRate(FromDIP(12), 0);
    strip_->Show(images_.size() > 1);
    layout->Add(strip_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    auto* controls = new wxBoxSizer(wxHORIZONTAL);
    previous_ = new wxButton(this, wxID_BACKWARD, "Previous");
    next_ = new wxButton(this, wxID_FORWARD, "Next");
    position_ = new PlainText(this, wxID_ANY, {});
    position_->SetName("Image position");
    auto* close = new wxButton(this, wxID_CLOSE, "Close");
    controls->Add(previous_, 0, wxRIGHT, FromDIP(6));
    controls->Add(next_, 0, wxRIGHT, FromDIP(12));
    controls->Add(position_, 0, wxALIGN_CENTER_VERTICAL);
    controls->AddStretchSpacer();
    controls->Add(close);
    layout->Add(controls, 0, wxEXPAND | wxALL, FromDIP(16));
    SetSizer(layout);
    SetEscapeId(wxID_CLOSE);
    SetAffirmativeId(wxID_CLOSE);

    previous_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (selected_ > 0) select(selected_ - 1); });
    next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (selected_ + 1 < images_.size()) select(selected_ + 1); });
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event) {
        if (event.GetKeyCode() == WXK_LEFT && selected_ > 0) select(selected_ - 1);
        else if (event.GetKeyCode() == WXK_RIGHT && selected_ + 1 < images_.size()) select(selected_ + 1);
        else event.Skip();
    });
    select(std::min(selected, images_.empty() ? 0 : images_.size() - 1));
    Fit();
    SetMinSize(GetSize());
    CentreOnParent();
}

void GalleryPreview::select(std::size_t index) {
    if (index >= images_.size()) return;
    selected_ = index;
    const auto& image = images_[index];
    const auto name = image.alt.empty() ? wxString::Format("Image %zu", index + 1) : image.alt;
    if (image.picture.IsOk()) {
        picture_->SetBitmap(
            wxBitmapBundle::FromBitmap(round_corners(image.picture, FromDIP(10) * image.picture.GetScaleFactor())));
        picture_->SetToolTip(name);
    } else {
        picture_->SetBitmap(wxBitmapBundle{});
    }
    picture_->Show(image.picture.IsOk());
    unavailable_->SetLabelText("Image unavailable: " + name);
    unavailable_->Show(!image.picture.IsOk());
    caption_->SetLabelText(image.alt);
    caption_->Show(!image.alt.empty());
    details_->SetLabelText(image.details);
    details_->Show(!image.details.empty());
    position_->SetLabelText(wxString::Format("%zu of %zu", index + 1, images_.size()));
    previous_->Enable(index > 0);
    next_->Enable(index + 1 < images_.size());
    for (std::size_t i = 0; i < frames_.size(); ++i) static_cast<Thumbnail*>(frames_[i])->set_selected(i == index);
    if (!frames_.empty()) {
        int unit_x = 1, unit_y = 1;
        strip_->GetScrollPixelsPerUnit(&unit_x, &unit_y);
        const auto left = frames_[index]->GetPosition().x;
        if (left < 0 || left + frames_[index]->GetSize().x > strip_->GetClientSize().x) {
            int view_x = 0, view_y = 0;
            strip_->GetViewStart(&view_x, &view_y);
            strip_->Scroll(std::max(0, view_x + left / std::max(1, unit_x)), view_y);
        }
    }
    Layout();
}

} // namespace openui::wx::detail
