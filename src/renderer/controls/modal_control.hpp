#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>
#include <wx/timer.h>
#include <wx/weakref.h>

#include <chrono>
#include <functional>

class wxBoxSizer;
class wxButton;
class wxScrolledWindow;
class wxSizeEvent;
class wxStaticText;

namespace openui::wx::detail {

class ModalBackdrop;
class ModalCard;

// A hidden placeholder that keeps the modal's place in the layout and shows upstream's dialog
// over the whole panel: a dimmed backdrop and a card holding the title, a close button and
// the content. Like upstream, the X, Escape and a click on the backdrop dismiss it. The
// dialog never runs a nested event loop, so streaming updates keep flowing; the renderer
// disables the content behind it instead. It opens as upstream's does over 150 ms: the backdrop
// fades in as the card rises into place, unless the desktop turns animation off.
class ModalControl final : public DisplayPanel {
public:
    // The dialog covers `host`, the panel the document is shown in.
    ModalControl(wxWindow* parent, wxWindow& host);
    ~ModalControl() override;
    ModalControl(const ModalControl&) = delete;
    ModalControl& operator=(const ModalControl&) = delete;
    bool Show(bool show = true) override;

    void set_on_close(std::function<void()> on_close) { on_close_ = std::move(on_close); }
    bool update(const wxString& title, int width, bool open);
    void fit();
    bool showing() const;
    // Whether the dialog is still arriving.
    bool opening() const { return opening_.IsRunning(); }
    // The backdrop over the host, which holds the card.
    wxWindow* overlay() const { return overlay_.get(); }
    wxWindow* card() const;
    wxStaticText* title() const { return title_label_; }
    wxButton* close_button() const { return close_; }
    wxScrolledWindow* content() const { return content_; }
    wxBoxSizer* children() const { return children_; }

private:
    void request_close();
    void hide_overlay();
    void on_host_size(wxSizeEvent& event);
    ModalBackdrop* backdrop() const;
    void place_card();
    void on_opening(wxTimerEvent& event);

    wxWeakRef<wxWindow> host_;
    wxWeakRef<wxWindow> overlay_;
    ModalCard* card_ = nullptr;
    wxStaticText* title_label_ = nullptr;
    wxButton* close_ = nullptr;
    wxScrolledWindow* content_ = nullptr;
    wxBoxSizer* children_ = nullptr;
    std::function<void()> on_close_;
    wxWeakRef<wxWindow> return_focus_;
    wxRect card_rect_;
    wxTimer opening_;
    std::chrono::steady_clock::time_point opened_at_;
    double arrived_ = 1;
    wxString title_;
    int width_ = 0;
    bool open_ = false;
    bool dismissed_ = false;
    bool initialized_ = false;
};

} // namespace openui::wx::detail
