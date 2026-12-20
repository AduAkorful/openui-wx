#include "controls/modal_control.hpp"

#include "platform/gtk_accessibility.hpp"
#include "theme/calm_theme.hpp"
#include "theme/easing.hpp"
#include "theme/vector_icons.hpp"

#include <wx/bmpbuttn.h>
#include <wx/dcclient.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace openui::wx::detail {

namespace {

// Upstream's modal: a 12 pixel radius, space-m padding in the header and body, an 18 pixel X
// in a 28 pixel button, and at most 90% of the width and 85% of the height it covers.
constexpr int card_radius = 12;
constexpr int padding = 12;
constexpr int close_size = 28;
constexpr int close_icon = 18;
constexpr int width_percent = 90;
constexpr int height_percent = 85;
// Upstream's overlay token: black at 40% in the light theme and 60% in the dark one.
constexpr double backdrop_light = 0.4;
constexpr double backdrop_dark = 0.6;
// Upstream's arrival: 150 ms of ease-out, the card rising from 2% of its height below its place.
constexpr auto opening_duration = std::chrono::milliseconds(150);
constexpr int opening_frame_ms = 16;
constexpr double opening_rise = 0.02;

wxColour backdrop_colour() {
    return with_alpha(*wxBLACK, calm_palette().dark ? backdrop_dark : backdrop_light);
}

} // namespace

// The dimmed backdrop over the panel. It composes over the page, so the page shows through,
// and a click on it, outside the card, dismisses the dialog. While the dialog arrives the
// backdrop and the card's shadow fade in together.
class ModalBackdrop final : public wxPanel {
public:
    explicit ModalBackdrop(wxWindow* host) {
        // Must precede Create, so the backdrop composes over the page.
        SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
        Create(host, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE, "openui-modal");
        Hide();
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    }

    void set_card(wxWindow* card) { card_ = card; }
    void set_opacity(double opacity) {
        if (opacity_ == opacity) return;
        opacity_ = opacity;
        Refresh();
    }

private:
    void paint() {
        wxPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const auto size = GetClientSize();
        const bool fading = opacity_ < 1;
        if (fading) gc->BeginLayer(opacity_);
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->SetBrush(wxBrush(backdrop_colour()));
        gc->DrawRectangle(0, 0, size.x, size.y);
        if (card_) {
            // Upstream's card casts a wide, soft shadow; the card paints its own surface over it.
            const auto rect = card_->GetRect();
            const auto& palette = calm_palette();
            paint_raised(*gc, wxRect2DDouble(rect.x, rect.y, rect.width, rect.height), FromDIP(card_radius),
                         palette.surface, palette, GetDPIScaleFactor());
        }
        if (fading) gc->EndLayer();
    }

    wxWindow* card_ = nullptr;
    double opacity_ = 1;
};

// The dialog's surface: a rounded card with a hairline border and a rule under its header.
class ModalCard final : public wxPanel {
public:
    explicit ModalCard(wxWindow* parent) {
        // The backdrop shows past the rounded corners.
        SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
        Create(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    }

    void set_rule(int y) {
        if (rule_ == y) return;
        rule_ = y;
        Refresh();
    }

private:
    void paint() {
        wxPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        // Hairlines are placed on pixel centres already; the context must not shift them again.
        gc->DisableOffset();
        const auto& palette = calm_palette();
        const auto size = GetClientSize();
        const double radius = FromDIP(card_radius);
        gc->SetBrush(wxBrush(palette.surface));
        gc->SetPen(wxPen(palette.line, 1));
        gc->DrawRoundedRectangle(0.5, 0.5, size.x - 1, size.y - 1, radius);
        if (rule_ > 0) gc->StrokeLine(1, rule_ + 0.5, size.x - 1, rule_ + 0.5);
    }

    int rule_ = 0;
};

ModalControl::ModalControl(wxWindow* parent, wxWindow& host) : DisplayPanel(parent), host_(&host) {
    wxPanel::Show(false);
    auto* overlay = new ModalBackdrop(&host);
    overlay_ = overlay;
    card_ = new ModalCard(overlay);
    overlay->set_card(card_);
    const auto& palette = calm_palette();
    card_->SetForegroundColour(palette.ink);

    title_label_ = new wxStaticText(card_, wxID_ANY, wxString{}, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    auto font = title_label_->GetFont();
    font.SetWeight(wxFONTWEIGHT_MEDIUM);
    title_label_->SetFont(font);
    title_label_->SetForegroundColour(palette.ink);
    // Upstream's close control is a bare X in the secondary text colour.
    close_ = new wxBitmapButton(card_, wxID_CLOSE, vector_icon("x", close_icon, palette.sub), wxDefaultPosition,
                                FromDIP(wxSize(close_size, close_size)), wxBORDER_NONE);
    close_->SetToolTip("Close");
    content_ = new Display<wxScrolledWindow>(card_, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                             wxVSCROLL | wxTAB_TRAVERSAL);
    content_->SetBackgroundColour(palette.surface);
    content_->SetScrollRate(0, FromDIP(16));
    children_ = new wxBoxSizer(wxVERTICAL);
    content_->SetSizer(children_);

    auto* header = new wxBoxSizer(wxHORIZONTAL);
    header->Add(title_label_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    header->Add(close_, 0, wxALIGN_CENTER_VERTICAL);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(header, 0, wxEXPAND | wxALL, FromDIP(padding));
    // Each child keeps half of upstream's 12 pixel gap around itself, so the body inset makes
    // up the rest of its padding.
    layout->Add(content_, 1, wxEXPAND | wxALL, FromDIP(padding / 2));
    card_->SetSizer(layout);
#if defined(__linux__) && defined(__WXGTK3__)
    const auto& atk = GtkAccessibility::get();
    atk.set_role(card_->GetHandle(), atk.role("dialog"));
    atk.set_role(title_label_->GetHandle(), atk.role("heading"));
    set_gtk_accessible_name(close_->GetHandle(), "Close");
#endif

    close_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { request_close(); });
    overlay->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
        // Clicks inside the card land on the card itself; the backdrop only hears the rest.
        if (!card_->GetRect().Contains(event.GetPosition())) request_close();
    });
    overlay->Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event) {
        if (event.GetKeyCode() == WXK_ESCAPE && showing()) {
            request_close();
            return;
        }
        event.Skip();
    });
    overlay->Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        const auto& palette = calm_palette();
        title_label_->SetForegroundColour(palette.ink);
        close_->SetBitmap(vector_icon("x", close_icon, palette.sub));
        content_->SetBackgroundColour(palette.surface);
        overlay_->Refresh();
        event.Skip();
    });
    host.Bind(wxEVT_SIZE, &ModalControl::on_host_size, this);
    opening_.Bind(wxEVT_TIMER, &ModalControl::on_opening, this);
}

ModalControl::~ModalControl() {
    opening_.Stop();
    if (host_) host_->Unbind(wxEVT_SIZE, &ModalControl::on_host_size, this);
    if (overlay_ && !overlay_->IsBeingDeleted()) overlay_->Destroy();
}

wxWindow* ModalControl::card() const {
    return card_;
}

bool ModalControl::Show(bool show) {
    // The placeholder itself is never shown; hiding it (on removal) also hides the dialog.
    if (!show) hide_overlay();
    return wxPanel::Show(false);
}

bool ModalControl::showing() const {
    return overlay_ && overlay_->IsShown();
}

void ModalControl::on_host_size(wxSizeEvent& event) {
    event.Skip();
    if (showing()) fit();
}

bool ModalControl::update(const wxString& title, int width, bool open) {
    if (!overlay_) return false;
    const bool changed = !initialized_ || title_ != title || width_ != width || open_ != open;
    if (title_ != title || !initialized_) {
        title_label_->SetLabelText(title);
#if defined(__linux__) && defined(__WXGTK3__)
        set_gtk_accessible_name(card_->GetHandle(), title);
#endif
    }
    title_ = title;
    width_ = width;
    // A local dismissal holds until the runtime reports the modal closed.
    if (!open) dismissed_ = false;
    open_ = open;
    initialized_ = true;
    const bool show = open && !dismissed_;
    if (show && !overlay_->IsShown()) {
        auto* focus = wxWindow::FindFocus();
        if (!focus || !overlay_->IsDescendant(focus)) return_focus_ = focus;
        // The card is placed before the backdrop shows, so neither appears where it ends up.
        arrived_ = motion_enabled() ? 0 : 1;
        backdrop()->set_opacity(arrived_);
        fit();
        overlay_->Show();
        overlay_->Raise();
        if (arrived_ < 1) {
            opened_at_ = std::chrono::steady_clock::now();
            opening_.Start(opening_frame_ms);
        }
        // Children are created after this node in the same refresh, so focus them afterwards.
        const wxWeakRef<wxWindow> overlay(overlay_.get());
        CallAfter([this, overlay] {
            if (!overlay || !overlay->IsShown()) return;
            auto* focus = wxWindow::FindFocus();
            if (!focus || !overlay->IsDescendant(focus)) content_->SetFocus();
            focus = wxWindow::FindFocus();
            if (!focus || !overlay->IsDescendant(focus)) close_->SetFocus();
        });
    } else if (!show) {
        hide_overlay();
    } else if (changed) {
        fit();
    }
    return changed;
}

void ModalControl::fit() {
    if (!overlay_ || !host_) return;
    const auto area = host_->GetClientSize();
    overlay_->SetSize(0, 0, area.x, area.y);
    content_->FitInside();
    // Upstream sizes are a fixed width capped at 90% of the viewport, and grow with their
    // content up to 85% of its height, where the body scrolls.
    const int width = std::max(0, std::min(FromDIP(width_), area.x * width_percent / 100));
    const int tallest = area.y * height_percent / 100;
    const auto header = title_label_->GetBestSize().y;
    const int chrome = std::max(header, close_->GetSize().y) + 2 * FromDIP(padding) + FromDIP(padding);
    const int body = children_->CalcMin().y;
    const int height = std::max(0, std::min(chrome + body, tallest));
    card_rect_ = wxRect((area.x - width) / 2, (area.y - height) / 2, width, height);
    place_card();
    card_->Layout();
    card_->set_rule(card_->GetSizer()->GetItem(std::size_t{0})->GetRect().GetBottom() + FromDIP(padding));
    content_->FitInside();
    overlay_->Refresh();
}

ModalBackdrop* ModalControl::backdrop() const {
    return static_cast<ModalBackdrop*>(overlay_.get());
}

void ModalControl::place_card() {
    const auto rise = static_cast<int>(std::lround((1 - arrived_) * opening_rise * card_rect_.height));
    card_->SetSize(card_rect_.x, card_rect_.y + rise, card_rect_.width, card_rect_.height);
}

void ModalControl::on_opening(wxTimerEvent&) {
    if (!overlay_) {
        opening_.Stop();
        return;
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - opened_at_);
    arrived_ = css_ease_out(elapsed / std::chrono::duration<double>(opening_duration));
    if (elapsed >= opening_duration) {
        arrived_ = 1;
        opening_.Stop();
    }
    place_card();
    backdrop()->set_opacity(arrived_);
}

void ModalControl::request_close() {
    if (!showing()) return;
    dismissed_ = true;
    hide_overlay();
    if (on_close_) on_close_();
}

void ModalControl::hide_overlay() {
    if (!overlay_ || !overlay_->IsShown()) return;
    // Upstream closes at once.
    opening_.Stop();
    arrived_ = 1;
    backdrop()->set_opacity(1);
    overlay_->Hide();
    // Runs after the renderer re-enables the content behind the dialog.
    const wxWeakRef<wxWindow> focus(return_focus_.get());
    CallAfter([focus] {
        if (focus && focus->IsShownOnScreen() && focus->IsEnabled()) focus->SetFocus();
    });
}

} // namespace openui::wx::detail
