// Exporting traces, replay files and failing-prefix reproductions, and opening replay files.
#include "workbench_frame.hpp"

namespace openui::workbench {

void Workbench::export_trace() {
    if (capturing_ || trace_.events().empty()) return;
    wxFileDialog dialog(this, "Export trace summary", {}, "openui-trace.jsonl", "JSON Lines (*.jsonl)|*.jsonl",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return;
    const auto& events = trace_.events();
    const auto& sample = events[std::min<std::size_t>(1, events.size() - 1)];
    const auto message = "Save a metadata summary to:\n" + dialog.GetPath()
        + "\n\nIncludes sequence, session and revision IDs, relative times, event kinds, results, and counts."
          "\nOmits source, prompts, and form state. The summary cannot be replayed."
        + "\n\nSample event: " + display(trace_name(sample.kind)) + " · " + display(trace_result(sample.result));
    wxMessageDialog confirmation(this, message, "Review trace export", wxOK | wxCANCEL);
    confirmation.SetOKLabel("Export summary");
    if (confirmation.ShowModal() != wxID_OK) return;

    wxTempFile file(dialog.GetPath());
    const auto summary = trace_.summary_jsonl();
    const bool saved = file.IsOpened() && file.Write(summary.data(), summary.size()) && file.Commit();
    SetStatusText(saved ? "Trace summary exported." : "Could not save the trace summary.");
}

void Workbench::export_replay_file() {
    if (capturing_ || !trace_.can_export_replay()) return;
    wxFileDialog dialog(this, "Export replay file", {}, "openui-trace.ouwxtrace",
                        "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return;
    const auto& events = trace_.events();
    const auto& sample = events[std::min<std::size_t>(1, events.size() - 1)];
    const wxString inputs = trace_.includes_text_input()
        ? "\nAlso includes typed text, control IDs, focus and caret positions, and runtime state fingerprints."
        : wxString{};
    const auto message = "Save a replay file to:\n" + dialog.GetPath()
        + "\n\nIncludes raw source bytes, event results, revisions, component types and parent indexes, and diagnostic "
          "codes."
          "\nAvailable renderer measurements include runtime and native reconciliation durations and widget operations "
          "with session-local IDs."
        + inputs + "\nExport only non-sensitive sessions. Recorded source and opted-in text are stored verbatim."
        + "\n\nSample event: " + display(trace_name(sample.kind)) + " · " + display(trace_result(sample.result))
        + display(" · ") + wxString::Format("%zu source bytes", sample.bytes.size());
    wxMessageDialog confirmation(this, message, "Export unredacted source?", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING);
    confirmation.SetYesNoLabels("Export source", "Cancel");
    if (confirmation.ShowModal() != wxID_YES) return;
    SetStatusText(trace_.write_replay(dialog.GetPath()) ? "Replay file exported." : "Could not save the replay file.");
}

void Workbench::export_failing_prefix() {
    if (current_mode_ != Mode::trace || !first_trace_difference_) return;
    const auto count = first_trace_difference_->event;
    wxFileDialog destination(this, "Export failing prefix", {}, "failing-prefix.ouwxtrace",
                             "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (destination.ShowModal() != wxID_OK) return;
    const auto path = destination.GetPath();
    if (review_failing_prefix(count, path) && !save_failing_prefix(path, count)) {
        SetStatusText("Could not save the failing prefix.");
    }
}

bool Workbench::save_failing_prefix(const wxString& path, std::size_t count) {
    if (!trace_.write_failing_prefix(path, count)) return false;
#ifdef __WXMSW__
    trace_prefix_command_->SetName("PowerShell reproduction command");
    trace_prefix_command_->SetToolTip("Copy this command into PowerShell.");
#else
    trace_prefix_command_->SetName("Shell reproduction command");
#endif
    trace_prefix_command_->ChangeValue(trace_check_command(path));
    trace_prefix_command_->SetInsertionPoint(0);
    trace_prefix_command_->Show();
    trace_differences_page_->Layout();
    SetStatusText("Failing prefix exported. Copy the reproduction command from the Differences tab.");
    return true;
}

bool Workbench::review_failing_prefix(std::size_t count, const wxString& path) {
    wxDialog review(this, wxID_ANY, "Review failing prefix", wxDefaultPosition, FromDIP(wxSize(700, 430)),
                    wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* layout = new wxBoxSizer(wxVERTICAL);
    auto* description = new wxStaticText(&review, wxID_ANY,
                                         wxString::Format("Export events 1 through %zu to ", count) + path
                                             + "\nSource and typed values are saved verbatim. Select an event and page "
                                               "through its payload to review it.");
    description->Wrap(FromDIP(650));
    layout->Add(description, 0, wxEXPAND | wxALL, FromDIP(8));

    auto* columns = new wxBoxSizer(wxHORIZONTAL);
    auto* rows = new wxListBox(&review, wxID_ANY);
    rows->SetName("Included trace events");
    auto* preview = readonly_text(&review, "Included event preview");
    auto* preview_column = new wxBoxSizer(wxVERTICAL);
    auto* pagination = new wxBoxSizer(wxHORIZONTAL);
    pagination->Add(new wxStaticText(&review, wxID_ANY, "Payload page"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT,
                    FromDIP(6));
    auto* page = new wxSpinCtrl(&review, wxID_ANY, {}, wxDefaultPosition, FromDIP(wxSize(90, -1)),
                                wxSP_ARROW_KEYS | wxTE_PROCESS_ENTER, 1, 1, 1, "payload-page");
    auto* page_count = new wxStaticText(&review, wxID_ANY, "of 1");
    pagination->Add(page, 0, wxRIGHT, FromDIP(6));
    pagination->Add(page_count, 0, wxALIGN_CENTER_VERTICAL);
    preview_column->Add(pagination, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    preview_column->Add(preview, 1, wxEXPAND);

    columns->Add(rows, 1, wxEXPAND | wxRIGHT, FromDIP(8));
    columns->Add(preview_column, 2, wxEXPAND);
    layout->Add(columns, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(8));

    const auto& events = trace_.events();
    for (std::size_t i = 0; i < count; ++i) {
        const auto& event = events[i];
        auto label = wxString::Format("%zu  ", i + 1) + display(trace_name(event.kind));
        if (has_source_bytes(event.kind) || event.kind == TraceKind::text_edit) {
            label += wxString::Format("  (%zu bytes)", event.bytes.size());
        }
        rows->Append(label);
    }
    const auto show_payload = [this, preview, rows, page] {
        const auto selection = rows->GetSelection();
        if (selection == wxNOT_FOUND) return;
        const auto& event = trace_.events()[static_cast<std::size_t>(selection)];
        wxString text = display(trace_name(event.kind)) + "\n";
        if (event.metrics) text += format_stream_metrics(event.metrics, {}) + "\n\n";
        if (!event.input_key.empty()) text += "Control  " + escaped_trace_bytes(event.input_key) + "\n";
        if (event.kind == TraceKind::text_position && !event.input_key.empty()) {
            text += wxString::Format("Caret  %llu", static_cast<unsigned long long>(event.caret));
        } else if (has_source_bytes(event.kind) || event.kind == TraceKind::text_edit) {
            const auto offset =
                std::min(event.bytes.size(), static_cast<std::size_t>(page->GetValue() - 1) * trace_preview_bytes);
            const auto bytes = std::string_view(event.bytes).substr(offset, trace_preview_bytes);
            text += wxString::Format("Bytes [%zu, %zu) of %zu\n", offset, offset + bytes.size(), event.bytes.size());
            text += bytes.empty() ? wxString("(Empty)") : escaped_trace_bytes(bytes);
        }
        preview->ChangeValue(text);
        preview->SetInsertionPoint(0);
    };
    const auto select_event = [this, rows, page, page_count, pagination, show_payload] {
        const auto selection = rows->GetSelection();
        if (selection == wxNOT_FOUND) return;
        const auto size = trace_.events()[static_cast<std::size_t>(selection)].bytes.size();
        const auto pages =
            static_cast<int>(std::max<std::size_t>(1, (size + trace_preview_bytes - 1) / trace_preview_bytes));
        page->SetRange(1, pages);
        page->SetValue(1);
        page->Enable(pages > 1);
        page_count->SetLabel(wxString::Format("of %d", pages));
        pagination->Layout();
        show_payload();
    };
    rows->Bind(wxEVT_LISTBOX, [select_event](wxCommandEvent&) { select_event(); });
    page->Bind(wxEVT_SPINCTRL, [show_payload](wxSpinEvent&) { show_payload(); });
    page->Bind(wxEVT_TEXT_ENTER, [show_payload](wxCommandEvent&) { show_payload(); });
    rows->SetSelection(0);
    select_event();

    auto* buttons = review.CreateSeparatedButtonSizer(wxOK | wxCANCEL);
    auto* export_button = static_cast<wxButton*>(review.FindWindow(wxID_OK));
    auto* cancel = static_cast<wxButton*>(review.FindWindow(wxID_CANCEL));
    export_button->SetLabel("Export prefix");
    cancel->SetDefault();
    cancel->SetFocus();
    layout->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(8));
    review.SetSizer(layout);
    review.SetMinSize(FromDIP(wxSize(500, 300)));
    return review.ShowModal() == wxID_OK;
}

void Workbench::clear_prefix_command() {
    if (!trace_prefix_command_->IsShown()) return;
    trace_prefix_command_->Clear();
    trace_prefix_command_->Hide();
    trace_differences_page_->Layout();
}

void Workbench::open_replay_file() {
    if (capturing_) return;
    wxFileDialog dialog(this, "Open replay file", {}, {}, "OpenUI WX replay files (*.ouwxtrace)|*.ouwxtrace",
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() == wxID_OK && !load_replay_file(dialog.GetPath())) {
        SetStatusText("Invalid or unsupported replay file.");
    }
}

bool Workbench::load_replay_file(const wxString& path) {
    if (capturing_) return false;
    auto imported = SourceTrace::read_replay(path);
    if (!imported) return false;
    clear_prefix_command();
    trace_ = std::move(*imported);
    trace_rows_->Clear();
    tabs_->ChangeSelection(tabs_->FindPage(trace_rows_->GetParent()));
    replay_trace();
    return true;
}

} // namespace openui::workbench
