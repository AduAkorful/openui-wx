#include "theme/svg_path.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <numbers>

namespace openui::wx::detail {

namespace {

// A quarter circle drawn as one cubic keeps its controls this far along the tangents.
constexpr double kappa = 0.5522847498307936;

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    void skip_separators() {
        while (at_ < text_.size()
               && (text_[at_] == ' ' || text_[at_] == ',' || text_[at_] == '\t' || text_[at_] == '\n'
                   || text_[at_] == '\r')) {
            ++at_;
        }
    }

    bool done() {
        skip_separators();
        return at_ >= text_.size();
    }

    // The next command letter, if one comes next.
    std::optional<char> command() {
        skip_separators();
        if (at_ < text_.size() && std::isalpha(static_cast<unsigned char>(text_[at_]))) return text_[at_++];
        return std::nullopt;
    }

    bool number_follows() {
        skip_separators();
        if (at_ >= text_.size()) return false;
        const char next = text_[at_];
        return next == '-' || next == '+' || next == '.' || (next >= '0' && next <= '9');
    }

    // A number, which SVG lets run into the next: "4.039-9.69" and ".5.5" are two each.
    std::optional<double> number() {
        if (!number_follows()) return std::nullopt;
        std::size_t end = at_;
        if (text_[end] == '-' || text_[end] == '+') ++end;
        const auto digits = [&] {
            const auto start = end;
            while (end < text_.size() && text_[end] >= '0' && text_[end] <= '9') ++end;
            return end > start;
        };
        bool any = digits();
        if (end < text_.size() && text_[end] == '.') {
            ++end;
            any = digits() || any;
        }
        if (!any) return std::nullopt;
        if (end < text_.size() && (text_[end] == 'e' || text_[end] == 'E')) {
            auto exponent = end + 1;
            if (exponent < text_.size() && (text_[exponent] == '-' || text_[exponent] == '+')) ++exponent;
            if (exponent < text_.size() && text_[exponent] >= '0' && text_[exponent] <= '9') {
                end = exponent;
                digits();
            }
        }
        // from_chars takes no leading '+', and reads the same in every locale.
        const auto first = text_[at_] == '+' ? at_ + 1 : at_;
        double value = 0;
        const auto [stop, error] = std::from_chars(text_.data() + first, text_.data() + end, value);
        if (error != std::errc{} || stop != text_.data() + end || !std::isfinite(value)) return std::nullopt;
        at_ = end;
        return value;
    }

    // An arc's flag, a single 0 or 1 that SVG lets run into what follows.
    std::optional<bool> flag() {
        skip_separators();
        if (at_ >= text_.size() || (text_[at_] != '0' && text_[at_] != '1')) return std::nullopt;
        return text_[at_++] == '1';
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;
};

class Builder {
public:
    void move(PathPoint to) {
        steps_.push_back({PathOp::move, {to}});
        current_ = start_ = to;
    }

    void line(PathPoint to) {
        steps_.push_back({PathOp::line, {to}});
        current_ = to;
    }

    void cubic(PathPoint first, PathPoint second, PathPoint to) {
        steps_.push_back({PathOp::cubic, {first, second, to}});
        current_ = to;
    }

    // A quadratic curve is the cubic whose controls lie two thirds of the way to its control.
    void quadratic(PathPoint control, PathPoint to) {
        const auto toward = [&control](PathPoint from) {
            return PathPoint{from.x + 2.0 / 3.0 * (control.x - from.x), from.y + 2.0 / 3.0 * (control.y - from.y)};
        };
        cubic(toward(current_), toward(to), to);
    }

    void close() {
        steps_.push_back({PathOp::close, {}});
        current_ = start_;
    }

    // SVG's elliptical arc, from the endpoint form to the centre form of its implementation
    // notes, drawn as one cubic for each quarter turn or less.
    void arc(double rx, double ry, double rotation, bool large, bool sweep, PathPoint to) {
        const auto from = current_;
        if (from.x == to.x && from.y == to.y) return;
        rx = std::abs(rx);
        ry = std::abs(ry);
        if (rx == 0 || ry == 0) {
            line(to);
            return;
        }
        const double phi = rotation * std::numbers::pi / 180.0;
        const double cos_phi = std::cos(phi);
        const double sin_phi = std::sin(phi);
        const double half_x = (from.x - to.x) / 2;
        const double half_y = (from.y - to.y) / 2;
        const double x1 = cos_phi * half_x + sin_phi * half_y;
        const double y1 = -sin_phi * half_x + cos_phi * half_y;
        // Radii too small to reach the end grow until they just do.
        if (const double reach = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry); reach > 1) {
            rx *= std::sqrt(reach);
            ry *= std::sqrt(reach);
        }
        const double numerator = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
        const double denominator = rx * rx * y1 * y1 + ry * ry * x1 * x1;
        const double scale = (large == sweep ? -1 : 1) * std::sqrt(std::max(0.0, numerator / denominator));
        const double centre_x1 = scale * rx * y1 / ry;
        const double centre_y1 = -scale * ry * x1 / rx;
        const double centre_x = cos_phi * centre_x1 - sin_phi * centre_y1 + (from.x + to.x) / 2;
        const double centre_y = sin_phi * centre_x1 + cos_phi * centre_y1 + (from.y + to.y) / 2;
        const auto angle = [](double ux, double uy, double vx, double vy) {
            return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        };
        const double start = angle(1, 0, (x1 - centre_x1) / rx, (y1 - centre_y1) / ry);
        double turn =
            angle((x1 - centre_x1) / rx, (y1 - centre_y1) / ry, (-x1 - centre_x1) / rx, (-y1 - centre_y1) / ry);
        if (!sweep && turn > 0) turn -= 2 * std::numbers::pi;
        if (sweep && turn < 0) turn += 2 * std::numbers::pi;
        const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(turn) / (std::numbers::pi / 2) - 1e-9)));
        const double step = turn / pieces;
        const double reach = 4.0 / 3.0 * std::tan(step / 4);
        const auto place = [&](double x, double y) {
            return PathPoint{centre_x + cos_phi * rx * x - sin_phi * ry * y,
                             centre_y + sin_phi * rx * x + cos_phi * ry * y};
        };
        for (int piece = 0; piece < pieces; ++piece) {
            const double a = start + piece * step;
            const double b = a + step;
            const auto end = piece + 1 == pieces ? to : place(std::cos(b), std::sin(b));
            cubic(place(std::cos(a) - reach * std::sin(a), std::sin(a) + reach * std::cos(a)),
                  place(std::cos(b) + reach * std::sin(b), std::sin(b) - reach * std::cos(b)), end);
        }
    }

    // An ellipse as four quarter turns, clockwise from its rightmost point, as SVG draws it.
    void ellipse(double cx, double cy, double rx, double ry) {
        move({cx + rx, cy});
        cubic({cx + rx, cy + kappa * ry}, {cx + kappa * rx, cy + ry}, {cx, cy + ry});
        cubic({cx - kappa * rx, cy + ry}, {cx - rx, cy + kappa * ry}, {cx - rx, cy});
        cubic({cx - rx, cy - kappa * ry}, {cx - kappa * rx, cy - ry}, {cx, cy - ry});
        cubic({cx + kappa * rx, cy - ry}, {cx + rx, cy - kappa * ry}, {cx + rx, cy});
        close();
    }

    // A rectangle whose corners are quarter ellipses, in SVG's order from the top edge.
    void rectangle(double x, double y, double width, double height, double rx, double ry) {
        rx = std::min(std::abs(rx), width / 2);
        ry = std::min(std::abs(ry), height / 2);
        if (rx == 0 || ry == 0) rx = ry = 0;
        const double right = x + width;
        const double bottom = y + height;
        move({x + rx, y});
        line({right - rx, y});
        if (rx > 0) cubic({right - rx + kappa * rx, y}, {right, y + ry - kappa * ry}, {right, y + ry});
        line({right, bottom - ry});
        if (rx > 0) cubic({right, bottom - ry + kappa * ry}, {right - rx + kappa * rx, bottom}, {right - rx, bottom});
        line({x + rx, bottom});
        if (rx > 0) cubic({x + rx - kappa * rx, bottom}, {x, bottom - ry + kappa * ry}, {x, bottom - ry});
        line({x, y + ry});
        if (rx > 0) cubic({x, y + ry - kappa * ry}, {x + rx - kappa * rx, y}, {x + rx, y});
        close();
    }

    PathPoint current() const { return current_; }
    std::vector<PathStep> take() { return std::move(steps_); }

private:
    std::vector<PathStep> steps_;
    PathPoint current_;
    PathPoint start_;
};

bool read_path(std::string_view data, Builder& path) {
    Reader reader(data);
    char command = 0;
    // The last curve's second control, which S and T reflect.
    std::optional<PathPoint> last_cubic;
    std::optional<PathPoint> last_quadratic;
    bool started = false;
    while (!reader.done()) {
        if (const auto next = reader.command()) {
            command = *next;
        } else if (command == 0 || command == 'z' || command == 'Z') {
            return false;
        }
        const bool relative = std::islower(static_cast<unsigned char>(command)) != 0;
        const auto origin = path.current();
        const auto point = [&]() -> std::optional<PathPoint> {
            const auto x = reader.number();
            const auto y = x ? reader.number() : std::nullopt;
            if (!y) return std::nullopt;
            return relative ? PathPoint{origin.x + *x, origin.y + *y} : PathPoint{*x, *y};
        };
        const auto reflect = [&origin](const std::optional<PathPoint>& control) {
            return control ? PathPoint{2 * origin.x - control->x, 2 * origin.y - control->y} : origin;
        };
        std::optional<PathPoint> cubic_control;
        std::optional<PathPoint> quadratic_control;
        switch (std::toupper(static_cast<unsigned char>(command))) {
        case 'M': {
            const auto to = point();
            if (!to) return false;
            path.move(*to);
            started = true;
            // Pairs after a move are lines.
            command = relative ? 'l' : 'L';
            break;
        }
        case 'L': {
            const auto to = point();
            if (!to || !started) return false;
            path.line(*to);
            break;
        }
        case 'H': {
            const auto x = reader.number();
            if (!x || !started) return false;
            path.line({relative ? origin.x + *x : *x, origin.y});
            break;
        }
        case 'V': {
            const auto y = reader.number();
            if (!y || !started) return false;
            path.line({origin.x, relative ? origin.y + *y : *y});
            break;
        }
        case 'C': {
            const auto first = point();
            const auto second = first ? point() : std::nullopt;
            const auto to = second ? point() : std::nullopt;
            if (!to || !started) return false;
            path.cubic(*first, *second, *to);
            cubic_control = second;
            break;
        }
        case 'S': {
            const auto second = point();
            const auto to = second ? point() : std::nullopt;
            if (!to || !started) return false;
            path.cubic(reflect(last_cubic), *second, *to);
            cubic_control = second;
            break;
        }
        case 'Q': {
            const auto control = point();
            const auto to = control ? point() : std::nullopt;
            if (!to || !started) return false;
            path.quadratic(*control, *to);
            quadratic_control = control;
            break;
        }
        case 'T': {
            const auto to = point();
            if (!to || !started) return false;
            const auto control = reflect(last_quadratic);
            path.quadratic(control, *to);
            quadratic_control = control;
            break;
        }
        case 'A': {
            const auto rx = reader.number();
            const auto ry = rx ? reader.number() : std::nullopt;
            const auto rotation = ry ? reader.number() : std::nullopt;
            const auto large = rotation ? reader.flag() : std::nullopt;
            const auto sweep = large ? reader.flag() : std::nullopt;
            const auto to = sweep ? point() : std::nullopt;
            if (!to || !started) return false;
            path.arc(*rx, *ry, *rotation, *large, *sweep, *to);
            break;
        }
        case 'Z':
            if (!started) return false;
            path.close();
            break;
        default: return false;
        }
        last_cubic = cubic_control;
        last_quadratic = quadratic_control;
    }
    return started;
}

std::optional<std::vector<double>> numbers(std::string_view text) {
    Reader reader(text);
    std::vector<double> values;
    while (!reader.done()) {
        const auto value = reader.number();
        if (!value) return std::nullopt;
        values.push_back(*value);
    }
    return values;
}

} // namespace

std::optional<std::vector<PathStep>> parse_svg_path(std::string_view data) {
    Builder path;
    if (!read_path(data, path)) return std::nullopt;
    return path.take();
}

std::optional<std::vector<PathShape>> parse_icon_shapes(std::string_view encoded) {
    std::vector<PathShape> shapes;
    while (!encoded.empty()) {
        const auto end = encoded.find(';');
        auto part = encoded.substr(0, end);
        encoded = end == std::string_view::npos ? std::string_view{} : encoded.substr(end + 1);
        PathShape shape;
        if (part.starts_with('F')) {
            shape.filled = true;
            part.remove_prefix(1);
        }
        if (part.size() < 2 || part[1] != ' ') return std::nullopt;
        const char kind = part.front();
        const auto body = part.substr(2);
        Builder path;
        if (kind == 'p') {
            if (!read_path(body, path)) return std::nullopt;
        } else {
            const auto values = numbers(body);
            if (!values) return std::nullopt;
            const auto& v = *values;
            const auto count = [&v](std::size_t wanted) { return v.size() == wanted; };
            if (kind == 'c' && count(3)) {
                path.ellipse(v[0], v[1], v[2], v[2]);
            } else if (kind == 'e' && count(4)) {
                path.ellipse(v[0], v[1], v[2], v[3]);
            } else if (kind == 'r' && count(6)) {
                path.rectangle(v[0], v[1], v[2], v[3], v[4], v[5]);
            } else if (kind == 'l' && count(4)) {
                path.move({v[0], v[1]});
                path.line({v[2], v[3]});
            } else if ((kind == 'y' || kind == 'g') && v.size() >= 4 && v.size() % 2 == 0) {
                path.move({v[0], v[1]});
                for (std::size_t at = 2; at < v.size(); at += 2) path.line({v[at], v[at + 1]});
                if (kind == 'g') path.close();
            } else {
                return std::nullopt;
            }
        }
        shape.steps = path.take();
        shapes.push_back(std::move(shape));
    }
    return shapes;
}

} // namespace openui::wx::detail
