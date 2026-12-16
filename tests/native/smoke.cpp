#include <wx/app.h>
#include <wx/evtloop.h>
#include <wx/frame.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

class SmokeApp final : public wxApp {
public:
    bool OnInit() override {
        auto* frame = new wxFrame(nullptr, wxID_ANY, "OpenUI WX display smoke test");
        auto* input = new wxTextCtrl(frame, wxID_ANY, wxString::FromUTF8("OpenUI WX \xE2\x9C\x93"));
        auto* layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(input, 0, wxEXPAND | wxALL, frame->FromDIP(12));
        frame->SetSizerAndFit(layout);
        frame->Show();

        CallAfter([this, frame, input] {
            const bool passed = input->GetParent() == frame && input->IsShownOnScreen()
                && input->GetValue() == wxString::FromUTF8("OpenUI WX \xE2\x9C\x93");
            frame->Destroy();
            GetMainLoop()->Exit(passed ? 0 : 1);
        });
        return true;
    }
};

wxIMPLEMENT_APP(SmokeApp);
