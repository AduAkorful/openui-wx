#include "theme/vector_icons.hpp"

#include "theme/lucide.hpp"
#include "theme/svg_path.hpp"

#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/vector.h>

#include <algorithm>
#include <memory>

namespace openui::wx::detail {

namespace {

// Lucide's stroke on its 24-unit grid.
constexpr double grid = 24.0;
constexpr double stroke_width = 2.0;
constexpr int largest_size = 512;

void add(wxGraphicsPath& path, const std::vector<PathStep>& steps) {
    for (const auto& step : steps) {
        const auto& [first, second, third] = step.points;
        switch (step.op) {
        case PathOp::move:
            path.MoveToPoint(first.x, first.y);
            break;
        case PathOp::line:
            path.AddLineToPoint(first.x, first.y);
            break;
        case PathOp::cubic:
            path.AddCurveToPoint(first.x, first.y, second.x, second.y, third.x, third.y);
            break;
        case PathOp::close:
            path.CloseSubpath();
            break;
        }
    }
}

// Fills, then strokes, each element on a context already scaled to the grid, as SVG paints them.
void draw(wxGraphicsContext& gc, const std::vector<PathShape>& shapes, const wxColour& colour) {
    const auto pen = gc.CreatePen(wxGraphicsPenInfo(colour).Width(stroke_width).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND));
    for (const auto& shape : shapes) {
        auto path = gc.CreatePath();
        add(path, shape.steps);
        if (shape.filled) {
            gc.SetPen(*wxTRANSPARENT_PEN);
            gc.SetBrush(wxBrush(colour));
            gc.FillPath(path);
        }
        gc.SetPen(pen);
        gc.SetBrush(*wxTRANSPARENT_BRUSH);
        gc.StrokePath(path);
    }
}

wxBitmap render(const std::vector<PathShape>& shapes, int pixels, const wxColour& colour, double scale) {
    wxImage image(pixels, pixels);
    image.InitAlpha();
    std::fill_n(image.GetAlpha(), pixels * pixels, static_cast<unsigned char>(0));
    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(image));
        if (!gc) return {};
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->Scale(pixels / grid, pixels / grid);
        draw(*gc, shapes, colour);
    }
    wxBitmap bitmap(image);
    if (scale != 1.0) bitmap.SetScaleFactor(scale);
    return bitmap;
}

wxBitmapBundle draw_icon(std::string_view encoded, int size, const wxColour& colour) {
    const auto shapes = parse_icon_shapes(encoded);
    if (!shapes) return {};
    // Two resolutions cover normal and doubled displays; the bundle scales between them.
    wxVector<wxBitmap> bitmaps;
    for (const double scale : {1.0, 2.0}) {
        if (auto bitmap = render(*shapes, static_cast<int>(size * scale), colour, scale); bitmap.IsOk()) {
            bitmaps.push_back(bitmap);
        }
    }
    return bitmaps.empty() ? wxBitmapBundle{} : wxBitmapBundle::FromBitmaps(bitmaps);
}

} // namespace

wxBitmapBundle vector_icon(const wxString& name, int size, const wxColour& colour) {
    if (size <= 0 || size > largest_size) return {};
    const auto icon = lucide_icon(name.utf8_string());
    return icon ? draw_icon(*icon, size, colour) : wxBitmapBundle{};
}

ResolvedIcon resolve_icon(const wxString& name, const wxString& category, int size, const wxColour& colour) {
    if (auto art = vector_icon(name, size, colour); art.IsOk()) return {std::move(art), true};
    return {vector_icon(wxString::FromUTF8(std::string(lucide_fallback_name(category.utf8_string()))), size, colour),
            false};
}

} // namespace openui::wx::detail
