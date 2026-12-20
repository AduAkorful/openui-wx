#include "controls/markdown_control.hpp"

#include "controls/code_view.hpp"
#include "controls/plain_text.hpp"
#include "controls/relayout.hpp"
#include "controls/table_grid.hpp"
#include "markdown/markdown_layout.hpp"
#include "platform/gtk_label_links.hpp"
#include "theme/calm_theme.hpp"

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/wupdlock.h>

#include <algorithm>
#include <initializer_list>

namespace openui::wx::detail {

wxDEFINE_EVENT(EVT_OPENUI_RELAYOUT, wxCommandEvent);

namespace {

wxString utf8(std::string_view value) {
    return value.empty() ? wxString{} : wxString::FromUTF8(value.data(), value.size());
}

std::string hex(const wxColour& colour) { return colour.GetAsString(wxC2S_HTML_SYNTAX).utf8_string(); }

#if defined(__linux__) && defined(__WXGTK3__)
template <typename Function>
Function gtk(const char* name) {
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}
#endif

constexpr int cell_readable_width = 160;
constexpr int cell_padding = 6;
constexpr int check_gap = 4;

} // namespace

WrapLabel::WrapLabel(wxWindow* parent, int readable_width, long style)
    : wxStaticText(parent, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize, wxST_NO_AUTORESIZE | style),
      readable_width_(readable_width) {
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto set_wrap = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_line_wrap");
    static const auto set_mode = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_line_wrap_mode");
    if (set_wrap) set_wrap(GetHandle(), 1);
    // PANGO_WRAP_WORD_CHAR: words wrap whole, and a word wider than the line breaks.
    if (set_mode) set_mode(GetHandle(), 2);
#endif
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        fit_height();
        event.Skip();
    });
}

WrapLabel::~WrapLabel() {
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto disconnect = gtk<void (*)(void*, unsigned long)>("g_signal_handler_disconnect");
    for (const auto handler : {focus_handler_, press_handler_, blur_handler_}) {
        if (handler && disconnect) disconnect(GetHandle(), handler);
    }
#endif
}

void WrapLabel::apply_selectable() const {
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto set = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_selectable");
    if (set) set(GetHandle(), selectable_ && !walking_links_ ? 1 : 0);
#endif
}

void WrapLabel::set_selectable(bool selectable) {
    if (selectable_ == selectable) return;
    selectable_ = selectable;
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto connect =
        gtk<unsigned long (*)(void*, const char*, void (*)(), void*, void*, int)>("g_signal_connect_data");
    walking_links_ = false;
    apply_selectable();
    if (selectable && !focus_handler_ && connect) {
        // wxGTK's own focus handler stops GTK's Tab walk at every static text, links and all,
        // so it is blocked here and this label's handler decides alone.
        using Lookup = unsigned (*)(const char*, unsigned long);
        using Block = unsigned (*)(void*, int, unsigned, unsigned, void*, void*, void*);
        static const auto lookup = gtk<Lookup>("g_signal_lookup");
        static const auto label_type = gtk<unsigned long (*)()>("gtk_label_get_type");
        static const auto block = gtk<Block>("g_signal_handlers_block_matched");
        constexpr int match_id = 1 << 0;   // G_SIGNAL_MATCH_ID
        constexpr int match_data = 1 << 4; // G_SIGNAL_MATCH_DATA
        if (lookup && label_type && block) {
            if (const auto id = lookup("focus", label_type())) {
                block(GetHandle(), match_id | match_data, id, 0, nullptr, nullptr, static_cast<wxWindow*>(this));
            }
        }
        focus_handler_ = connect(GetHandle(), "focus", reinterpret_cast<void (*)()>(&WrapLabel::on_gtk_focus), this,
                                 nullptr, 0);
        const auto restore = reinterpret_cast<void (*)()>(&WrapLabel::on_gtk_pointer_or_blur);
        press_handler_ = connect(GetHandle(), "button-press-event", restore, this, nullptr, 0);
        blur_handler_ = connect(GetHandle(), "focus-out-event", restore, this, nullptr, 0);
    }
#endif
}

#if defined(__linux__) && defined(__WXGTK3__)
int WrapLabel::on_gtk_focus(GtkWidget* widget, int, void* self) {
    auto* label = static_cast<WrapLabel*>(self);
    // A selectable GtkLabel joins the focus chain. Stopping GTK's focus walk here sends Tab on
    // to the next control, unless the label's own links should take it.
    if (!label->tab_stop()) {
        static const auto stop = gtk<void (*)(void*, const char*)>("g_signal_stop_emission_by_name");
        if (stop) stop(widget, "focus");
        return 0;
    }
    // Tab into a selectable label selects all its text and leaves no link focused, so Enter
    // would open nothing. While the keyboard walks its links the label is a plain linked
    // label, which GtkLabel's own handler moves through link by link.
    static const auto is_focus = gtk<int (*)(GtkWidget*)>("gtk_widget_is_focus");
    if (label->selectable_ && !label->walking_links_ && is_focus && !is_focus(widget)) {
        label->walking_links_ = true;
        label->apply_selectable();
    }
    return 0;
}

int WrapLabel::on_gtk_pointer_or_blur(GtkWidget*, void*, void* self) {
    // A press, or focus moving on, ends the keyboard's walk: the text takes selection again,
    // before GtkLabel handles the press.
    auto* label = static_cast<WrapLabel*>(self);
    if (label->walking_links_) {
        label->walking_links_ = false;
        label->apply_selectable();
    }
    return 0;
}
#endif

void WrapLabel::set_single_line(bool single_line) {
    if (single_line_ == single_line) return;
    single_line_ = single_line;
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto set_wrap = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_line_wrap");
    static const auto set_ellipsize = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_ellipsize");
    if (set_wrap) set_wrap(GetHandle(), single_line ? 0 : 1);
    // PANGO_ELLIPSIZE_END
    if (set_ellipsize) set_ellipsize(GetHandle(), single_line ? 3 : 0);
#endif
    InvalidateBestSize();
    fit_height();
}

void WrapLabel::set_end_aligned() {
    if (HasFlag(wxALIGN_RIGHT)) return;
    SetWindowStyleFlag(GetWindowStyleFlag() | wxALIGN_RIGHT);
#if defined(__linux__) && defined(__WXGTK3__)
    static const auto set_xalign = gtk<void (*)(GtkWidget*, float)>("gtk_label_set_xalign");
    static const auto set_justify = gtk<void (*)(GtkWidget*, int)>("gtk_label_set_justify");
    if (set_xalign) set_xalign(GetHandle(), 1.0f);
    // GTK_JUSTIFY_RIGHT
    if (set_justify) set_justify(GetHandle(), 1);
#endif
    Refresh();
}

int WrapLabel::height_for(int width) const {
    if (single_line_) return wxStaticText::DoGetBestSize().y;
#if defined(__linux__) && defined(__WXGTK3__)
    // GTK's own height-for-width query includes the size request wxWidgets last set on the
    // widget, so a label could never shrink back; the label's Pango layout is measured instead.
    using Layout = void*;
    static const auto get_layout = gtk<Layout (*)(GtkWidget*)>("gtk_label_get_layout");
    static const auto copy = gtk<Layout (*)(Layout)>("pango_layout_copy");
    static const auto set_width = gtk<void (*)(Layout, int)>("pango_layout_set_width");
    static const auto set_wrap = gtk<void (*)(Layout, int)>("pango_layout_set_wrap");
    static const auto pixel_size = gtk<void (*)(Layout, int*, int*)>("pango_layout_get_pixel_size");
    static const auto unref = gtk<void (*)(void*)>("g_object_unref");
    if (get_layout && copy && set_width && set_wrap && pixel_size && unref && width > 0) {
        if (auto* label = get_layout(GetHandle())) {
            auto* layout = copy(label);
            constexpr int pango_scale = 1024;
            set_width(layout, width * pango_scale);
            set_wrap(layout, 2); // PANGO_WRAP_WORD_CHAR, as the label wraps
            int measured_width = 0;
            int height = 0;
            pixel_size(layout, &measured_width, &height);
            unref(layout);
            return height;
        }
    }
#endif
    (void)width;
    return wxStaticText::DoGetBestSize().y;
}

wxSize WrapLabel::DoGetBestSize() const {
    // wxGTK measures the label unwrapped: the width of its longest line.
    const auto natural = wxStaticText::DoGetBestSize();
#if defined(__linux__) && defined(__WXGTK3__)
    if (single_line_) return natural;
    const int readable = FromDIP(readable_width_);
    if (natural.x > readable) return {readable, height_for(readable)};
#endif
    return natural;
}

void WrapLabel::fit_height() {
    const int width = GetSize().x;
    if (width <= 0) return;
    const int height = height_for(width);
    if (GetMinSize().y == height) return;
    SetMinSize({-1, height});
    request_relayout(*this);
}

#if !(defined(__linux__) && defined(__WXGTK3__))
// Without GTK links the class stays incomplete; nothing is ever allocated.
class GtkLabelLinks {};
#endif

MarkdownLabel::MarkdownLabel(wxWindow* parent, int readable_width, long style)
    : WrapLabel(parent, readable_width, style) {
#if defined(__linux__) && defined(__WXGTK3__)
    links_ = std::make_unique<GtkLabelLinks>(GetHandle(), this, [](void* owner, const char* uri) {
        auto* label = static_cast<MarkdownLabel*>(owner);
        if (label->on_link_) label->on_link_(uri);
    });
#endif
    // Upstream's text is the browser's, which a reader can select and copy.
    set_selectable(true);
}

MarkdownLabel::~MarkdownLabel() = default;

bool MarkdownLabel::native_links() const {
#if defined(__linux__) && defined(__WXGTK3__)
    return links_ && links_->ready();
#else
    return false;
#endif
}

bool MarkdownLabel::set(const InlineMarkup& markup) {
    const auto plain = utf8(markup.plain);
    if (markup_ == markup.markup && plain_ == plain) return false;
    markup_ = markup.markup;
    // wxGTK's GetLabelText strips a decoded literal ampersand as a mnemonic, so the plain text
    // is kept for hosts and label queries.
    plain_ = plain;
    linked_ = markup.linked;
    wxStaticText::SetLabelText(plain_);
#if defined(__linux__) && defined(__WXGTK3__)
    // GTK takes the markup itself, since wxWidgets' markup has no links.
    if (markup.styled && links_) links_->set_markup(utf8(markup.markup));
#elif wxUSE_MARKUP
    if (markup.styled) SetLabelMarkup(utf8(markup.markup));
#endif
    InvalidateBestSize();
    fit_height();
    return true;
}

struct MarkdownView::Slot {
    MarkdownBlock::Kind kind = MarkdownBlock::Kind::paragraph;
    int depth = 0;
    int quote = 0;
    bool ordered = false;
    bool task = false;
    std::size_t columns = 0;
    wxBoxSizer* row = nullptr;
    wxStaticText* marker = nullptr;
    wxCheckBox* check = nullptr;
    MarkdownLabel* label = nullptr;
    CodeView* code = nullptr;
    TableGrid* table = nullptr;
    std::vector<MarkdownLabel*> cells;
    wxStaticLine* rule = nullptr;

    // Whether the block can show in this slot's controls.
    bool fits(const MarkdownBlock& block) const {
        return block.kind == kind && block.depth == depth && block.quote == quote && (block.number > 0) == ordered
            && (block.task != MarkdownTask::none) == task
            && (kind != MarkdownBlock::Kind::table || block.table.align.size() == columns);
    }
};

MarkdownView::MarkdownView(wxWindow* parent, MarkdownOptions options)
    : DisplayPanel(parent), options_(options), blocks_(new wxBoxSizer(wxVERTICAL)) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(blocks_, 1, wxEXPAND);
    SetSizer(outer);
    Bind(wxEVT_PAINT, [this](wxPaintEvent&) { paint(); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        Refresh(false);
        event.Skip();
    });
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        render();
        event.Skip();
    });
}

MarkdownView::~MarkdownView() = default;

bool MarkdownView::has_links() const {
    return std::ranges::any_of(slots_, [](const Slot& slot) {
        return (slot.label && slot.label->has_links())
            || std::ranges::any_of(slot.cells, [](const MarkdownLabel* cell) { return cell->has_links(); });
    });
}

wxColour MarkdownView::fill_colour() const {
    const auto palette = calm_palette();
    if (variant_ == "card") return palette.surface;
    if (variant_ == "sunk") return palette.sunk;
    return GetParent()->GetBackgroundColour();
}

bool MarkdownView::update(std::string source, const wxString& variant, const wxString& size, bool heavy) {
    if (source_ == source && variant_ == variant && size_ == size && heavy_ == heavy) return false;
    if (source_ != source) parsed_ = parse_markdown(source, options_);
    source_ = std::move(source);
    variant_ = variant;
    size_ = size;
    heavy_ = heavy;
    render();
    return true;
}

MarkdownLabel* MarkdownView::make_label(wxWindow* parent, int readable_width) {
    auto* label = new MarkdownLabel(parent, readable_width);
    label->set_on_link([this](const std::string& url) {
        if (on_link_) on_link_(url);
    });
    return label;
}

MarkdownView::Slot MarkdownView::make_slot(const MarkdownBlock& block, std::size_t index) {
    using Kind = MarkdownBlock::Kind;
    Slot slot;
    slot.kind = block.kind;
    slot.depth = block.depth;
    slot.quote = block.quote;
    slot.ordered = block.number > 0;
    slot.task = block.task != MarkdownTask::none;
    slot.columns = block.kind == Kind::table ? block.table.align.size() : 0;
    slot.row = new wxBoxSizer(wxHORIZONTAL);
    // An item's marker hangs in its list's indent, right-aligned against the text.
    const bool item = block.kind == Kind::item;
    slot.row->AddSpacer(FromDIP(markdown_layout::indent(block) - (item ? markdown_layout::list_indent : 0)));
    if (item) {
        slot.marker = new PlainText(this, wxID_ANY, {}, wxDefaultPosition, wxDefaultSize,
                                       wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
        slot.marker->SetMinSize({FromDIP(markdown_layout::list_indent - markdown_layout::marker_gap), -1});
        slot.row->Add(slot.marker, 0, wxRIGHT, FromDIP(markdown_layout::marker_gap));
        if (slot.task) {
            // remark-gfm renders a task as a disabled checkbox before the item's text.
            slot.check = new wxCheckBox(this, wxID_ANY, {});
            slot.check->Disable();
            slot.row->Add(slot.check, 0, wxRIGHT, FromDIP(check_gap));
        }
    }
    switch (block.kind) {
    case Kind::paragraph:
    case Kind::heading:
    case Kind::item:
        slot.label = make_label(this);
        slot.row->Add(slot.label, 1);
        break;
    case Kind::code:
        slot.code = new CodeView(this, false, markdown_layout::code_padding);
        slot.row->Add(slot.code, 1);
        break;
    case Kind::table:
        slot.table = new TableGrid(this);
        slot.table->set_columns(static_cast<int>(slot.columns));
        slot.row->Add(slot.table, 1);
        break;
    case Kind::rule:
        slot.rule = new wxStaticLine(this);
        slot.row->Add(slot.rule, 1, wxALIGN_CENTER_VERTICAL);
        break;
    }
    blocks_->Insert(index, slot.row, 0, wxEXPAND | wxTOP, 0);
    return slot;
}

void MarkdownView::drop_slots(std::size_t from) {
    while (slots_.size() > from) {
        auto& slot = slots_.back();
        // Removing the row deletes the sizer, not the windows it holds.
        blocks_->Remove(static_cast<int>(slots_.size() - 1));
        for (wxWindow* window :
             std::initializer_list<wxWindow*>{slot.marker, slot.check, slot.label, slot.code, slot.table, slot.rule}) {
            if (window) window->Destroy();
        }
        slots_.pop_back();
    }
}

void MarkdownView::fill(Slot& slot, const MarkdownBlock& block, const std::string& before, const std::string& after) {
    using Kind = MarkdownBlock::Kind;
    const auto palette = calm_palette();
    auto font = GetParent()->GetFont();
    const int delta = size_ == "small" || size_ == "small-heavy" ? -1
                    : (size_ == "large" || size_ == "large-heavy" ? 2 : 0);
    font.SetPointSize(std::max(1, font.GetPointSize() + delta));
    font.SetWeight(heavy_ ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    InlineMarkupStyle style;
    // Upstream's inline code is a pill in the sunk tone; on a sunk card it steps darker.
    style.code_background = hex(variant_ == "sunk" ? mix(palette.sunk, palette.line, 0.5) : palette.sunk);
    style.strong_weight = "560"; // upstream's body-default-heavy
    style.italic = block.quote > 0;
    style.semibold = block.kind == Kind::heading;
    const auto show = [&](MarkdownLabel& label, const MarkdownInline& spans, InlineMarkupStyle label_style,
                          std::string_view open = {}, std::string_view close = {}) {
        if (label.GetFont() != font) label.SetFont(font);
        label_style.native_links = label.native_links();
        label.set(inline_markup(spans, label_style, open, close));
    };
    if (slot.marker) {
        const auto marker = utf8(markdown_layout::marker(block));
        if (slot.marker->GetFont() != font) slot.marker->SetFont(font);
        if (slot.marker->GetLabelText() != marker) slot.marker->SetLabelText(marker);
        slot.marker->SetForegroundColour(palette.sub);
    }
    if (slot.check) slot.check->SetValue(block.task == MarkdownTask::done);
    if (slot.label) show(*slot.label, block.spans, style, before, after);
    if (slot.code) {
        // Upstream trims the code it hands its CodeBlock.
        auto code = utf8(block.code);
        code.Trim(true).Trim(false);
        slot.code->update(code, block.language.empty() ? wxString("text") : utf8(block.language));
    }
    if (slot.table) {
        const auto& rows = block.table.rows;
        const std::size_t count = rows.size() * slot.columns;
        if (slot.cells.size() != count) {
            slot.table->cells()->Clear(false);
            for (auto* cell : slot.cells) cell->Destroy();
            slot.cells.clear();
            for (std::size_t i = 0; i < count; ++i) {
                auto* cell = make_label(slot.table, cell_readable_width);
                const auto align = block.table.align[i % slot.columns];
                const int horizontal = align == MarkdownAlign::center ? wxALIGN_CENTER_HORIZONTAL
                    : align == MarkdownAlign::right                   ? wxALIGN_RIGHT
                                                                      : wxALIGN_LEFT;
                slot.table->cells()->Add(cell, 0, horizontal | wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(cell_padding));
                slot.cells.push_back(cell);
            }
        }
        slot.table->SetBackgroundColour(fill_colour());
        for (std::size_t i = 0; i < count; ++i) {
            auto cell_style = style;
            cell_style.semibold = i < slot.columns; // the header row
            show(*slot.cells[i], rows[i / slot.columns][i % slot.columns], cell_style);
        }
    }
}

void MarkdownView::render() {
    wxWindowUpdateLocker freeze(this);
    SetBackgroundColour(fill_colour());
    std::size_t keep = 0;
    while (keep < slots_.size() && keep < parsed_.size() && slots_[keep].fits(parsed_[keep])) ++keep;
    drop_slots(keep);
    for (std::size_t i = keep; i < parsed_.size(); ++i) slots_.push_back(make_slot(parsed_[i], i));

    const auto gaps = markdown_layout::gaps(parsed_);
    const auto marks = markdown_layout::quote_marks(parsed_);
    wxString text;
    for (std::size_t i = 0; i < parsed_.size(); ++i) {
        auto& slot = slots_[i];
        fill(slot, parsed_[i], marks[i].open, marks[i].close);
        blocks_->GetItem(i)->SetBorder(FromDIP(gaps[i]));
        if (i) text += '\n';
        if (slot.label) text += slot.label->GetLabelText();
        if (slot.code) text += slot.code->code();
        for (std::size_t cell = 0; cell < slot.cells.size(); ++cell) {
            if (cell) text += cell % slot.columns ? '\t' : '\n';
            text += slot.cells[cell]->GetLabelText();
        }
    }
    text_ = std::move(text);
    // The card and sunk variants pad their text by 1rem.
    const bool card = variant_ == "card" || variant_ == "sunk";
    auto* item = GetSizer()->GetItem(blocks_);
    item->SetBorder(card ? FromDIP(markdown_layout::card_padding) : 0);
    item->SetFlag(wxEXPAND | (card ? wxALL : 0));
    InvalidateBestSize();
    Layout();
    Refresh(false);
}

void MarkdownView::paint() {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(GetParent()->GetBackgroundColour());
    dc.Clear();
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (!gc) return;
    const auto size = GetClientSize();
    const bool card = variant_ == "card" || variant_ == "sunk";
    if (card) {
        paint_rounded(*gc, {0, 0, double(size.x), double(size.y)}, FromDIP(markdown_layout::card_radius),
                      fill_colour());
    }
    // Each quote level draws one bar down the blocks it holds, at 70% of the text colour.
    gc->SetBrush(wxBrush(mix(fill_colour(), calm_palette().ink, 0.7)));
    gc->SetPen(*wxTRANSPARENT_PEN);
    const int left = card ? FromDIP(markdown_layout::card_padding) : 0;
    int deepest = 0;
    for (const auto& slot : slots_) deepest = std::max(deepest, slot.quote);
    for (int level = 1; level <= deepest; ++level) {
        for (std::size_t first = 0; first < slots_.size();) {
            if (slots_[first].quote < level) {
                ++first;
                continue;
            }
            std::size_t end = first;
            while (end < slots_.size() && slots_[end].quote >= level) ++end;
            const auto top = blocks_->GetItem(first)->GetRect();
            const auto bottom = blocks_->GetItem(end - 1)->GetRect();
            gc->DrawRectangle(left + FromDIP(markdown_layout::quote_indent) * (level - 1), top.y,
                              FromDIP(markdown_layout::quote_bar), bottom.GetBottom() + 1 - top.y);
            first = end;
        }
    }
}

} // namespace openui::wx::detail
