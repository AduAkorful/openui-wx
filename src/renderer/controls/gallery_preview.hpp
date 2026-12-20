#pragma once

#include <wx/bitmap.h>
#include <wx/dialog.h>

#include <vector>

class wxButton;
class wxScrolledWindow;
class wxStaticBitmap;
class wxStaticText;

namespace openui::wx::detail {

// Rounds a picture's corners with an anti-aliased alpha edge, `radius` in bitmap pixels.
wxBitmap round_corners(const wxBitmap& bitmap, double radius);

struct GalleryImage {
    wxBitmap picture;   // Invalid when the host has not approved the source.
    wxBitmap thumbnail;
    wxString alt;
    wxString details;
};

// ImageGallery's modal preview: one large image with its caption, a thumbnail strip, and
// previous and next. The dialog holds its own bitmaps, so a streamed update that replaces
// the gallery cannot invalidate it. Left and Right step through the images; Escape closes.
class GalleryPreview final : public wxDialog {
public:
    GalleryPreview(wxWindow* parent, std::vector<GalleryImage> images, std::size_t selected);

    void select(std::size_t index);
    std::size_t selected() const { return selected_; }

private:
    std::vector<GalleryImage> images_;
    std::size_t selected_ = 0;
    wxStaticBitmap* picture_;
    wxStaticText* unavailable_;
    wxStaticText* caption_;
    wxStaticText* details_;
    wxStaticText* position_;
    wxButton* previous_;
    wxButton* next_;
    wxScrolledWindow* strip_;
    std::vector<wxWindow*> frames_;
};

} // namespace openui::wx::detail
