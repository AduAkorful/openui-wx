#include "calm_controls.hpp"
#include "controls/display_panel.hpp"
#include "controls/media_controls.hpp"
#include "controls/plain_text.hpp"
#include "platform/gtk_accessibility.hpp"
#include "theme/vector_icons.hpp"

#include <wx/dcclient.h>
#include <wx/statbmp.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <memory>

namespace openui::wx::detail {
namespace {

wxColour parent_background(const wxWindow& window) {
    return window.GetParent() ? window.GetParent()->GetBackgroundColour() : calm_palette().surface;
}

CalmIcon icon_for(const wxString& tone) {
    if (tone == "success") return CalmIcon::success;
    if (tone == "warning") return CalmIcon::warning;
    if (tone == "danger") return CalmIcon::danger;
    return CalmIcon::info;
}

// The pill behind one tag.
class TagPill final : public DisplayPanel {
public:
    TagPill(wxWindow* parent, const wxString& text, const wxString& tone, int size, const wxBitmapBundle& icon)
        : DisplayPanel(parent), tone_(tone) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        label_ = new PlainText(this, wxID_ANY, {});
        label_->SetLabelText(text);
        // Upstream's sm, md and lg tags.
        static constexpr float scale[] = {0.82f, 0.9f, 1.0f};
        static constexpr int vertical[] = {1, 3, 5};
        static constexpr int horizontal[] = {8, 10, 13};
        size = std::clamp(size, 0, 2);
        auto font = parent->GetFont().Scaled(scale[size]);
        font.SetWeight(wxFONTWEIGHT_SEMIBOLD);
        label_->SetFont(font);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(label_, 0, wxTOP | wxBOTTOM, FromDIP(vertical[size]));
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        if (icon.IsOk()) {
            auto* image = new wxStaticBitmap(this, wxID_ANY, icon);
            row->Add(image, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(horizontal[size] - 2));
            row->Add(sizer, 0, wxLEFT | wxRIGHT, FromDIP(4));
            row->AddSpacer(FromDIP(horizontal[size] - 4));
        } else {
            row->Add(sizer, 0, wxLEFT | wxRIGHT, FromDIP(horizontal[size]));
        }
        SetSizer(row);
        label_->SetForegroundColour(look().ink);
        Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxPaintDC dc(this);
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            const wxRect2DDouble all(0, 0, GetClientSize().x, GetClientSize().y);
            // On a surface that paints behind its tags, the pill's corners show that surface.
            if (!surface_tag_tone(*this, tone_)) paint_rounded(*gc, inflate_all(all), 0, parent_background(*this));
            paint_rounded(*gc, all, all.m_height / 2, look().fill);
        });
    }

private:
    Tone look() const {
        if (const auto restyled = surface_tag_tone(*this, tone_)) return *restyled;
        // The pill is tinted over whatever the tags sit on, the page as well as a card.
        return calm_palette().tone(tone_, parent_background(*GetParent()));
    }

    static wxRect2DDouble inflate_all(const wxRect2DDouble& rect) {
        return {rect.m_x - 1, rect.m_y - 1, rect.m_width + 2, rect.m_height + 2};
    }

    wxStaticText* label_;
    wxString tone_;
};

} // namespace

TextBlock::TextBlock(wxWindow* parent, BlockKind kind)
    : DisplayPanel(parent), kind_(kind), title_(new PlainText(this, wxID_ANY, {})),
      body_(new PlainText(this, wxID_ANY, {})), frame_(new wxBoxSizer(wxVERTICAL)), arrival_(*this) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    auto* text = new wxBoxSizer(wxVERTICAL);
    text->Add(title_, 0, wxEXPAND);
    text->Add(body_, 0, wxEXPAND | wxTOP, FromDIP(2));
    auto* columns = new wxBoxSizer(wxHORIZONTAL);
    columns->AddSpacer(lead());
    columns->Add(text, 1, wxEXPAND);
    frame_->AddSpacer(0);
    frame_->Add(columns, 1, wxEXPAND | wxLEFT | wxRIGHT, 0);
    frame_->AddSpacer(0);
    SetSizer(frame_);
    apply_style();
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        apply_style();
        Refresh();
        event.Skip();
    });
}

int TextBlock::lead() const {
    switch (kind_) {
    case BlockKind::callout: return FromDIP(30);
    case BlockKind::step: return FromDIP(34);
    default: return 0;
    }
}

void TextBlock::apply_style() {
    const auto palette = calm_palette();
    const auto base = GetParent()->GetFont();
    auto title = base;
    auto body = base;
    switch (kind_) {
    case BlockKind::header:
        title = base.Scaled(1.6f);
        title.SetWeight(wxFONTWEIGHT_BOLD);
        break;
    case BlockKind::inline_header:
        title = base.Scaled(1.12f);
        title.SetWeight(wxFONTWEIGHT_BOLD);
        break;
    case BlockKind::callout:
        title.SetWeight(wxFONTWEIGHT_BOLD);
        break;
    case BlockKind::step:
        title.SetWeight(wxFONTWEIGHT_SEMIBOLD);
        body = base.Scaled(0.93f);
        break;
    }
    title_->SetFont(title);
    body_->SetFont(body);
    // A step's title line is as tall as its marker, which centres on it.
    title_->SetMinSize(kind_ == BlockKind::step ? wxSize(-1, FromDIP(22)) : wxDefaultSize);
    title_->SetForegroundColour(palette.ink);
    body_->SetForegroundColour(palette.sub);

    int vertical = 0;
    int horizontal = 0;
    int bottom = 0;
    if (kind_ == BlockKind::callout) {
        vertical = FromDIP(12);
        horizontal = FromDIP(14);
        bottom = vertical;
    } else if (kind_ == BlockKind::step) {
        // The gap below a step belongs to the step, so its connector runs through it.
        bottom = ordinal_ != 0 && ordinal_ < count_ ? FromDIP(14) : 0;
    } else if (kind_ == BlockKind::header) {
        bottom = FromDIP(8);
    }
    // wx sizers take one border width per item, so the vertical padding uses spacers.
    frame_->GetItem(static_cast<size_t>(0))->AssignSpacer(wxSize(0, vertical));
    frame_->GetItem(static_cast<size_t>(1))->SetBorder(horizontal);
    frame_->GetItem(static_cast<size_t>(2))->AssignSpacer(wxSize(0, bottom));
}

bool TextBlock::update(const wxString& text, const wxString& tone, int ordinal, int count) {
    if (text == text_ && tone == tone_ && ordinal == ordinal_ && count == count_) return false;
    const bool spacing = ordinal != ordinal_ || count != count_;
    text_ = text;
    tone_ = tone;
    ordinal_ = ordinal;
    count_ = count;
    const auto title = text.BeforeFirst('\n');
    const auto body = text.Contains("\n") ? text.AfterFirst('\n') : wxString{};
    if (title_->GetLabelText() != title) title_->SetLabelText(title);
    if (body_->GetLabelText() != body) body_->SetLabelText(body);
    body_->Show(!body.empty());
    if (spacing) apply_style();
    expose(title, body);
    InvalidateBestSize();
    Layout();
    Refresh();
    return true;
}

// What a screen reader is told beyond the text itself. Upstream renders these blocks as plain
// divs, so the roles follow what each block shows: a header's title is a heading, a danger or
// warning callout is an alert, and a step carries the number it draws.
void TextBlock::expose(const wxString& title, const wxString& body) {
#if defined(__linux__) && defined(__WXGTK3__)
    const auto& atk = GtkAccessibility::get();
    switch (kind_) {
    case BlockKind::header:
    case BlockKind::inline_header:
        atk.set_role(title_->GetHandle(), atk.role("heading"));
        break;
    case BlockKind::callout: {
        const bool alert = tone_ == "danger" || tone_ == "warning";
        atk.set_role(GetHandle(), atk.role(alert ? "alert" : "panel"));
        set_gtk_accessible_name(GetHandle(), title.empty() ? body : title);
        set_gtk_accessible_description(GetHandle(), title.empty() ? wxString{} : body);
        break;
    }
    case BlockKind::step:
        atk.set_role(GetHandle(), atk.role("list item"));
        set_gtk_accessible_name(GetHandle(), count_ > 0 ? wxString::Format("Step %d of %d: %s", ordinal_, count_, title)
                                                       : title);
        set_gtk_accessible_description(GetHandle(), body);
        break;
    }
#else
    (void)title;
    (void)body;
#endif
}

void TextBlock::arrive() {
    if (kind_ == BlockKind::callout) arrival_.start();
}

void TextBlock::paint() {
    wxPaintDC dc(this);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    // Hairlines are placed on pixel centres already; the context must not shift them again.
    gc->DisableOffset();
    const auto palette = calm_palette();
    const double scale = GetDPIScaleFactor();
    const auto size = GetClientSize();
    const wxRect2DDouble all(0, 0, size.x, size.y);
    gc->SetPen(*wxTRANSPARENT_PEN);
    gc->SetBrush(wxBrush(parent_background(*this)));
    gc->DrawRectangle(-1, -1, size.x + 2, size.y + 2);

    const auto line = title_->GetSize().y;
    const auto top = title_->GetPosition().y;
    if (kind_ == BlockKind::callout) {
        const auto tone = palette.tone(tone_);
        paint_rounded(*gc, all, FromDIP(12), tone.fill);
        const double glow = arrival_.level();
        if (glow > 0) {
            paint_rounded(*gc, all, FromDIP(12), with_alpha(palette.accent, 0.16 * glow));
            auto edge = gc->CreatePath();
            edge.AddRoundedRectangle(0.5, 0.5, size.x - 1, size.y - 1, FromDIP(12));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->SetPen(wxPen(with_alpha(palette.accent_ink, 0.85 * glow), FromDIP(1)));
            gc->StrokePath(edge);
        }
        const double box = FromDIP(18);
        paint_icon(*gc, icon_for(tone_), {static_cast<double>(FromDIP(14)), top + (line - box) / 2, box, box},
                   tone.ink, scale);
    } else if (kind_ == BlockKind::step && ordinal_ > 0) {
        const double radius = FromDIP(11);
        const double cx = radius;
        const double cy = top + line / 2.0;
        if (ordinal_ < count_) {
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(palette.line));
            gc->DrawRoundedRectangle(cx - FromDIP(1), cy + radius + FromDIP(4), FromDIP(2),
                                     size.y - (cy + radius + FromDIP(4)), FromDIP(1));
        }
        gc->SetBrush(wxBrush(palette.surface));
        gc->SetPen(wxPen(palette.accent_ink, FromDIP(2)));
        gc->DrawEllipse(cx - radius + FromDIP(1), cy - radius + FromDIP(1), 2 * radius - FromDIP(2),
                        2 * radius - FromDIP(2));
        auto font = GetFont().Scaled(0.85f);
        font.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(font, palette.accent_ink);
        const auto number = wxString::Format("%d", ordinal_);
        double width = 0;
        double height = 0;
        gc->GetTextExtent(number, &width, &height);
        gc->DrawText(number, cx - width / 2, cy - height / 2);
    }
}

TagStrip::TagStrip(wxWindow* parent) : DisplayPanel(parent), pills_(new wxWrapSizer(wxHORIZONTAL)) {
    SetSizer(pills_);
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        rebuild();
        event.Skip();
    });
}

bool TagStrip::update(const std::vector<wxString>& tags, const wxString& tone, const wxString& text, int size,
                      const wxString& icon, const wxString& category) {
    if (tags == tags_ && tone == tone_ && text == text_ && size == size_ && icon == icon_ && category == category_) {
        return false;
    }
    tags_ = tags;
    tone_ = tone;
    text_ = text;
    size_ = size;
    icon_ = icon;
    category_ = category;
    rebuild();
    return true;
}

wxSize TagStrip::DoGetBestClientSize() const {
    const int limit = FromDIP(480);
    const int gap = FromDIP(6);
    int width = 0;
    int line = 0;
    int line_height = 0;
    int height = 0;
    for (const auto* item : pills_->GetChildren()) {
        if (!item->GetWindow()) continue;
        const auto size = item->GetWindow()->GetBestSize();
        // Each pill keeps a gap on its right and below, as the wrap sizer lays it out.
        if (line > 0 && line + size.x + gap > limit) {
            height += line_height + gap;
            width = std::max(width, line);
            line = 0;
            line_height = 0;
        }
        line += size.x + gap;
        line_height = std::max(line_height, size.y);
    }
    width = std::max(width, line);
    return {width, height + line_height + gap};
}

void TagStrip::restyle() {
    if (!tags_.empty()) rebuild();
}

void TagStrip::rebuild() {
    SetBackgroundColour(parent_background(*this));
    // Over a surface that paints behind its tags, such as a picture, the strip stays clear.
    SetBackgroundStyle(surface_tag_tone(*this, tone_) ? wxBG_STYLE_PAINT : wxBG_STYLE_ERASE);
    pills_->Clear(true);
    wxBitmapBundle icon;
    if (!icon_.empty() || !category_.empty()) {
        static constexpr int icon_size[] = {12, 14, 16};
        const int pixels = icon_size[std::clamp(size_, 0, 2)];
        const auto restyled = surface_tag_tone(*this, tone_);
        icon = vector_icon(icon_, pixels, restyled ? restyled->ink : calm_palette().tone(tone_).ink);
        if (!icon.IsOk()) icon = resolve_icon(icon_, category_, pixels);
    }
    for (const auto& tag : tags_) {
        pills_->Add(new TagPill(this, tag, tone_, size_, icon), 0, wxRIGHT | wxBOTTOM, FromDIP(6));
    }
    InvalidateBestSize();
    Layout();
}

} // namespace openui::wx::detail
