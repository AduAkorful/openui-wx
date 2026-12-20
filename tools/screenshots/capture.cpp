// Streams an OpenUI Lang document into a RendererPanel and saves a screenshot of the finished
// page, for the README images. Run it on an X display with no window manager, such as Xvfb, so
// the frame sits undecorated at the screen origin. capture.sh drives it, and record.py records
// it streaming.
//
//   openuiwx_capture DOC OUT.png [--size 900x1090] [--chunk 24] [--interval 50]
//
// The document arrives in chunks of --chunk bytes every --interval milliseconds, as a model's
// output would. OUT.png is saved once the stream has finished and the arrival highlights have
// faded, and the window then closes.

#include <openui/wx/renderer_panel.hpp>

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/ffile.h>
#include <wx/frame.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/timer.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace {

// Long enough for the 1.3-second arrival highlight to fade completely.
constexpr int settle_ms = 1800;

class CaptureApp final : public wxApp {
public:
    void OnInitCmdLine(wxCmdLineParser& parser) override {
        static const wxCmdLineEntryDesc options[] = {
            {wxCMD_LINE_PARAM, nullptr, nullptr, "document", wxCMD_LINE_VAL_STRING, wxCMD_LINE_OPTION_MANDATORY},
            {wxCMD_LINE_PARAM, nullptr, nullptr, "output", wxCMD_LINE_VAL_STRING, wxCMD_LINE_OPTION_MANDATORY},
            {wxCMD_LINE_OPTION, nullptr, "size", "window size, WIDTHxHEIGHT", wxCMD_LINE_VAL_STRING, 0},
            {wxCMD_LINE_OPTION, nullptr, "chunk", "bytes per chunk", wxCMD_LINE_VAL_NUMBER, 0},
            {wxCMD_LINE_OPTION, nullptr, "interval", "milliseconds between chunks", wxCMD_LINE_VAL_NUMBER, 0},
            {wxCMD_LINE_NONE, nullptr, nullptr, nullptr, wxCMD_LINE_VAL_NONE, 0},
        };
        parser.SetDesc(options);
    }

    bool OnCmdLineParsed(wxCmdLineParser& parser) override {
        document_ = parser.GetParam(0);
        output_ = parser.GetParam(1);
        wxString size;
        if (parser.Found("size", &size)) {
            long width = 0;
            long height = 0;
            if (!size.BeforeFirst('x').ToLong(&width) || !size.AfterFirst('x').ToLong(&height) || width <= 0
                || height <= 0) {
                std::fprintf(stderr, "--size must look like 900x1090\n");
                return false;
            }
            size_ = wxSize(static_cast<int>(width), static_cast<int>(height));
        }
        parser.Found("chunk", &chunk_);
        parser.Found("interval", &interval_);
        return chunk_ > 0 && interval_ > 0;
    }

    bool OnInit() override {
        if (!wxApp::OnInit()) return false;
        wxInitAllImageHandlers();
        wxFFile file(document_, "rb");
        if (!file.IsOpened() || !file.ReadAll(&source_, wxConvUTF8)) {
            std::fprintf(stderr, "Could not read %s\n", static_cast<const char*>(document_.utf8_str()));
            return false;
        }
        bytes_ = source_.utf8_string();

        frame_ = new wxFrame(nullptr, wxID_ANY, "OpenUI WX", wxPoint(0, 0), size_);
        renderer_ = new openui::wx::RendererPanel(frame_);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(renderer_, 1, wxEXPAND);
        frame_->SetSizer(sizer);
        frame_->Show();

        session_ = renderer_->begin_stream();
        stream_timer_.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { next_chunk(); });
        stream_timer_.Start(static_cast<int>(interval_));
        return true;
    }

private:
    void next_chunk() {
        const auto length = std::min(bytes_.size() - offset_, static_cast<std::size_t>(chunk_));
        if (!applied(renderer_->append_chunk(session_, bytes_.substr(offset_, length)), "append_chunk")) return;
        offset_ += length;
        if (offset_ < bytes_.size()) return;
        stream_timer_.Stop();
        if (!applied(renderer_->finish_stream(session_), "finish_stream")) return;
        done_timer_.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { finish(); });
        done_timer_.StartOnce(settle_ms);
    }

    // Stops the capture with an error when the renderer refuses an update.
    bool applied(openui::wx::UpdateResult result, const char* call) {
        if (result == openui::wx::UpdateResult::applied) return true;
        std::fprintf(stderr, "%s returned UpdateResult %d at byte %zu\n", call, static_cast<int>(result), offset_);
        exit_code_ = 1;
        stream_timer_.Stop();
        frame_->Destroy();
        return false;
    }

    wxBitmap grab() const {
        wxBitmap shot(size_);
        wxMemoryDC memory(shot);
        wxScreenDC screen;
        memory.Blit(0, 0, size_.x, size_.y, &screen, 0, 0);
        memory.SelectObject(wxNullBitmap);
        return shot;
    }

    void finish() {
        if (!grab().SaveFile(output_, wxBITMAP_TYPE_PNG)) exit_code_ = 1;
        frame_->Destroy();
    }

    int OnExit() override { return exit_code_; }

    wxString document_;
    wxString output_;
    wxString source_;
    std::string bytes_;
    std::size_t offset_ = 0;
    wxSize size_{900, 1090};
    long chunk_ = 24;
    long interval_ = 50;
    int exit_code_ = 0;
    openui::wx::RendererPanel* renderer_ = nullptr;
    wxFrame* frame_ = nullptr;
    openui::wx::SessionId session_{};
    wxTimer stream_timer_;
    wxTimer done_timer_;
};

} // namespace

wxIMPLEMENT_APP(CaptureApp);
