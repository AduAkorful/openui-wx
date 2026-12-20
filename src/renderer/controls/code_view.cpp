#include "controls/code_view.hpp"

#include "markdown/highlight.hpp"
#include "theme/calm_theme.hpp"
#include "theme/vector_icons.hpp"

#include <wx/bmpbuttn.h>
#include <wx/clipbrd.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/wupdlock.h>

#if defined(__linux__) && defined(__WXGTK3__)
#include "platform/gtk_accessibility.hpp"
#include <dlfcn.h>
#endif

namespace openui::wx::detail {
namespace {

wxColour rgb(std::uint32_t colour) {
    return {static_cast<unsigned char>(colour >> 16), static_cast<unsigned char>(colour >> 8),
            static_cast<unsigned char>(colour)};
}

// Prism's themes set 13px code at a line height of 1.5.
constexpr int font_pixels = 13;
constexpr int radius = 8; // upstream rounds the block by .5rem
constexpr int button_inset = 8;
constexpr int max_lines = 60; // taller code scrolls inside the block
constexpr int copied_ms = 1000;

// GtkTextView spaces lines by whole pixels above and below; wxWidgets has no API for it.
void space_lines(wxTextCtrl& text, int pixels) {
#if defined(__linux__) && defined(__WXGTK3__)
    using SetPixels = void (*)(void*, int);
    static const auto above = reinterpret_cast<SetPixels>(dlsym(RTLD_DEFAULT, "gtk_text_view_set_pixels_above_lines"));
    static const auto below = reinterpret_cast<SetPixels>(dlsym(RTLD_DEFAULT, "gtk_text_view_set_pixels_below_lines"));
    auto* view = text.GetConnectWidget();
    if (!view || !above || !below) return;
    above(view, pixels / 2);
    below(view, pixels - pixels / 2);
#else
    (void)text;
    (void)pixels;
#endif
}

} // namespace

CodeView::CodeView(wxWindow* parent, bool always_dark, int padding)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxBORDER_NONE),
      copied_timer_(this),
      always_dark_(always_dark),
      padding_(padding) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    text_ = new wxTextCtrl(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                           wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP | wxTE_RICH2 | wxBORDER_NONE);
    wxFont font(wxFontInfo().Family(wxFONTFAMILY_TELETYPE));
    font.SetPixelSize({0, FromDIP(font_pixels)});
    text_->SetFont(font);
    space_lines(*text_, FromDIP(font_pixels) / 2);

    wxImage clear(16, 16);
    clear.InitAlpha();
    std::fill_n(clear.GetAlpha(), 16 * 16, 0);
    copy_ = new wxBitmapButton(this, wxID_ANY, wxBitmap(clear));
    // Upstream's copy control is a small secondary IconButton.
    style_button(*copy_, 1 | (1 << 3), true);
    set_copied(false);
    copy_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copy(); });

    auto* sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(text_, 1, wxEXPAND | wxLEFT | wxTOP | wxBOTTOM, FromDIP(padding_));
    sizer->Add(copy_, 0, wxALIGN_TOP | wxALL | wxRESERVE_SPACE_EVEN_IF_HIDDEN, FromDIP(button_inset));
    SetSizer(sizer);
    copy_->Hide();

    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        set_copied(copied_);
        restyle();
        event.Skip();
    });
    // The timer has this window as its owner, so its events come here.
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) { set_copied(false); }, copied_timer_.GetId());
    // The button shows while the pointer is over the block or focus is inside it.
    for (wxWindow* window :
         {static_cast<wxWindow*>(this), static_cast<wxWindow*>(text_), static_cast<wxWindow*>(copy_)}) {
        window->Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent& event) {
            update_hover();
            event.Skip();
        });
        window->Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& event) {
            update_hover();
            event.Skip();
        });
    }
    for (wxWindow* window : {static_cast<wxWindow*>(text_), static_cast<wxWindow*>(copy_)}) {
        window->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& event) {
            CallAfter([this] { update_hover(); });
            event.Skip();
        });
        window->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& event) {
            CallAfter([this] { update_hover(); });
            event.Skip();
        });
    }
    restyle();
}

const CodeTheme& CodeView::theme() const {
    return always_dark_ || calm_palette().dark ? code_theme_dark() : code_theme_light();
}

bool CodeView::update(const wxString& code, const wxString& language) {
    if (code == code_ && language == language_) return false;
    const bool text_changed = code != code_;
    code_ = code;
    language_ = language;
    if (text_changed) text_->ChangeValue(code_);
    text_->SetToolTip(language_);
    restyle();
    // The block grows with its code, as upstream's does, up to a bound past which it scrolls.
    int lines = 1;
    for (const auto c : code_) lines += c == '\n';
    const int line = text_->GetCharHeight() + FromDIP(font_pixels) / 2;
    const int height = std::min(lines, max_lines) * line + 2 * FromDIP(padding_) + FromDIP(4);
    SetMinSize({FromDIP(180), height});
    InvalidateBestSize();
    return true;
}

void CodeView::restyle() {
    const auto& palette = theme();
    const auto language = language_.ToStdString();
    const auto base = rgb(code_colour(palette, CodeToken::plain, language));
    SetBackgroundColour(rgb(palette.background));
    text_->SetBackgroundColour(rgb(palette.background));
    text_->SetForegroundColour(base);
    const auto utf8 = code_.utf8_string();
    wxWindowUpdateLocker freeze(text_);
    text_->SetStyle(0, text_->GetLastPosition(), wxTextAttr(base, rgb(palette.background)));
    // Runs count UTF-8 bytes; the control counts characters.
    std::size_t byte = 0;
    long position = 0;
    const auto advance = [&](std::size_t to) {
        for (; byte < to && byte < utf8.size(); ++byte)
            if ((static_cast<unsigned char>(utf8[byte]) & 0xc0) != 0x80) ++position;
    };
    for (const auto& run : highlight_code(utf8, language)) {
        advance(run.start);
        const long start = position;
        advance(run.start + run.length);
        if (run.token == CodeToken::plain) continue;
        wxTextAttr attr(rgb(code_colour(palette, run.token, language)));
        if (palette.italic & (1u << static_cast<unsigned>(run.token))) attr.SetFontStyle(wxFONTSTYLE_ITALIC);
        text_->SetStyle(start, position, attr);
    }
    Refresh(false);
}

void CodeView::paint() {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(GetParent()->GetBackgroundColour());
    dc.Clear();
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto size = GetClientSize();
    paint_rounded(*gc, {0, 0, static_cast<double>(size.x), static_cast<double>(size.y)}, FromDIP(radius),
                  rgb(theme().background));
}

void CodeView::copy() {
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(code_));
        wxTheClipboard->Flush();
        wxTheClipboard->Close();
    }
    set_copied(true);
    copied_timer_.StartOnce(copied_ms);
}

void CodeView::set_copied(bool copied) {
    copied_ = copied;
    const auto& palette = calm_palette();
    // Upstream turns the button to a double check in the success colour for a second.
    const auto colour = copied ? palette.tone("success").ink : palette.ink;
    const auto icon = vector_icon(copied ? "check-check" : "copy", 16, colour);
    if (icon.IsOk()) copy_->SetBitmap(icon);
    const wxString name = copied ? "Copied to clipboard" : "Copy code";
    copy_->SetToolTip(name);
#if defined(__linux__) && defined(__WXGTK3__)
    set_gtk_accessible_name(copy_->GetHandle(), name);
#endif
    update_hover();
}

void CodeView::update_hover() {
    if (!copy_) return;
    const auto* focus = wxWindow::FindFocus();
    const bool inside = GetScreenRect().Contains(wxGetMousePosition()) || focus == text_ || focus == copy_;
    copy_->Show(inside || copied_);
}

} // namespace openui::wx::detail
