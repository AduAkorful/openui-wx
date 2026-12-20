#include "controls/modal_control.hpp"

#include <wx/button.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/toplevel.h>

#include <algorithm>

namespace openui::wx::detail {

ModalControl::ModalControl(wxWindow* parent) : DisplayPanel(parent) {
    wxPanel::Show(false);
    auto* dialog = new wxDialog(wxGetTopLevelParent(parent), wxID_ANY, wxString{}, wxDefaultPosition, wxDefaultSize,
                                wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dialog_ = dialog;
    content_ = new Display<wxScrolledWindow>(dialog, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
    content_->SetScrollRate(0, FromDIP(16));
    children_ = new wxBoxSizer(wxVERTICAL);
    content_->SetSizer(children_);
    auto* close = new wxButton(dialog, wxID_CLOSE);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    layout->Add(content_, 1, wxEXPAND | wxALL, FromDIP(8));
    layout->Add(close, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    dialog->SetSizer(layout);
    // Escape, the Close button and the window manager's close all dismiss, like upstream's X,
    // Escape and backdrop click.
    dialog->SetEscapeId(wxID_CLOSE);
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { request_close(); });
    dialog->Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event) {
        if (!event.CanVeto()) {
            event.Skip();
            return;
        }
        event.Veto();
        request_close();
    });
}

ModalControl::~ModalControl() {
    if (dialog_ && !dialog_->IsBeingDeleted()) dialog_->Destroy();
}

bool ModalControl::Show(bool show) {
    // The placeholder itself is never shown; hiding it (on removal) also hides the dialog.
    if (!show) hide_dialog();
    return wxPanel::Show(false);
}

bool ModalControl::showing() const {
    return dialog_ && dialog_->IsShown();
}

bool ModalControl::update(const wxString& title, int width, bool open) {
    if (!dialog_) return false;
    const bool changed = !initialized_ || title_ != title || width_ != width || open_ != open;
    if (title_ != title || !initialized_) dialog_->SetTitle(title);
    if (width_ != width) fitted_ = {};
    title_ = title;
    width_ = width;
    // A local dismissal holds until the runtime reports the modal closed.
    if (!open) dismissed_ = false;
    open_ = open;
    initialized_ = true;
    const bool show = open && !dismissed_;
    if (show && !dialog_->IsShown()) {
        auto* focus = wxWindow::FindFocus();
        if (!focus || wxGetTopLevelParent(focus) != dialog_.get()) return_focus_ = focus;
        fit();
        dialog_->CentreOnParent();
        dialog_->Show();
        // Children are created after this node in the same refresh, so focus them afterwards.
        const wxWeakRef<wxDialog> dialog(dialog_.get());
        CallAfter([this, dialog] {
            if (!dialog || !dialog->IsShown()) return;
            auto* focus = wxWindow::FindFocus();
            if (!focus || wxGetTopLevelParent(focus) != dialog.get()) content_->SetFocus();
            if (!wxWindow::FindFocus()) dialog->SetFocus();
        });
    } else if (!show) {
        hide_dialog();
    }
    return changed;
}

void ModalControl::fit() {
    if (!dialog_) return;
    content_->FitInside();
    const int display = wxDisplay::GetFromWindow(dialog_.get());
    const auto area = wxDisplay(display == wxNOT_FOUND ? 0 : static_cast<unsigned>(display)).GetClientArea();
    const auto content = children_->CalcMin();
    content_->SetMinSize({-1, std::min(content.y, area.height * 3 / 4)});
    const auto best = dialog_->GetSizer()->CalcMin() + dialog_->GetSize() - dialog_->GetClientSize();
    // Upstream sizes are a fixed width capped at 90% of the viewport.
    const wxSize size(std::min(FromDIP(width_), area.width * 9 / 10),
                      std::min(best.y, area.height * 17 / 20));
    if (size != fitted_) {
        fitted_ = size;
        dialog_->SetSize(size);
    }
    dialog_->Layout();
}

void ModalControl::request_close() {
    if (!showing()) return;
    dismissed_ = true;
    hide_dialog();
    if (on_close_) on_close_();
}

void ModalControl::hide_dialog() {
    if (!dialog_ || !dialog_->IsShown()) return;
    dialog_->Hide();
    // Runs after the renderer re-enables the content behind the dialog.
    const wxWeakRef<wxWindow> focus(return_focus_.get());
    CallAfter([focus] {
        if (focus && focus->IsShownOnScreen() && focus->IsEnabled()) focus->SetFocus();
    });
}

} // namespace openui::wx::detail
