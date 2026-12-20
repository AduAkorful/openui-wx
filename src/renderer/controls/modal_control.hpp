#pragma once

#include "controls/display_panel.hpp"

#include <wx/panel.h>
#include <wx/weakref.h>

#include <functional>

class wxBoxSizer;
class wxDialog;
class wxScrolledWindow;

namespace openui::wx::detail {

// A hidden placeholder that keeps the modal's place in the layout and owns a modeless native
// dialog. Modeless display keeps streaming updates flowing; the renderer disables the content
// behind it instead of running a nested event loop.
class ModalControl final : public DisplayPanel {
public:
    explicit ModalControl(wxWindow* parent);
    ~ModalControl() override;
    bool Show(bool show = true) override;

    void set_on_close(std::function<void()> on_close) { on_close_ = std::move(on_close); }
    bool update(const wxString& title, int width, bool open);
    void fit();
    bool showing() const;
    wxDialog* dialog() const { return dialog_.get(); }
    wxScrolledWindow* content() const { return content_; }
    wxBoxSizer* children() const { return children_; }

private:
    void request_close();
    void hide_dialog();

    wxWeakRef<wxDialog> dialog_;
    wxScrolledWindow* content_ = nullptr;
    wxBoxSizer* children_ = nullptr;
    std::function<void()> on_close_;
    wxWeakRef<wxWindow> return_focus_;
    wxString title_;
    wxSize fitted_;
    int width_ = 0;
    bool open_ = false;
    bool dismissed_ = false;
    bool initialized_ = false;
};

} // namespace openui::wx::detail
