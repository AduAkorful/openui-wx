#include "theme/vector_icons.hpp"

#include <wx/brush.h>
#include <wx/graphics.h>
#include <wx/vector.h>
#include <wx/image.h>
#include <wx/tokenzr.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <string_view>
#include <vector>

namespace openui::wx::detail {

namespace {

// Each icon is a path on a 24 by 24 grid. Commands, each followed by its numbers:
//   M x y, L x y, C x1 y1 x2 y2 x y, Z   lines and curves, stroked
//   O cx cy r                            a stroked circle
//   E cx cy rx ry                        a stroked ellipse
//   R x y w h r                          a stroked rounded rectangle
//   A cx cy r from to                    a stroked clockwise arc, angles in degrees from east
//   D cx cy r                            a filled dot
constexpr std::string_view file_outline =
    "M 14 3 L 6 3 C 5 3 4 4 4 5 L 4 19 C 4 20 5 21 6 21 L 18 21 C 19 21 20 20 20 19 L 20 9 Z M 14 3 L 14 9 L 20 9";
constexpr std::string_view shield_outline = "M 12 22 C 12 22 20 18 20 12 L 20 5 L 12 2 L 4 5 L 4 12 C 4 18 12 22 12 22 Z";
constexpr std::string_view eye_outline =
    "M 2 12 C 4.5 7 8 5 12 5 C 16 5 19.5 7 22 12 C 19.5 17 16 19 12 19 C 8 19 4.5 17 2 12 Z O 12 12 3";

struct Icon {
    std::vector<std::string_view> names;
    std::vector<std::string_view> parts;
};

const std::vector<Icon>& icons() {
    static const std::vector<Icon> all{
        {{"check"}, {"M 20 6 L 9 17 L 4 12"}},
        {{"check-check"}, {"M 18 6 L 7 17 L 2 12 M 22 10 L 14.5 17.5 L 13 16"}},
        {{"x", "close"}, {"M 18 6 L 6 18 M 6 6 L 18 18"}},
        {{"plus"}, {"M 12 5 L 12 19 M 5 12 L 19 12"}},
        {{"minus"}, {"M 5 12 L 19 12"}},
        {{"search"}, {"O 11 11 7 M 20 20 L 16 16"}},
        {{"home", "house"}, {"M 3 10 L 12 3 L 21 10 L 21 20 L 3 20 Z M 9.5 20 L 9.5 14 L 14.5 14 L 14.5 20"}},
        {{"settings", "cog", "gear"},
         {"O 12 12 3 O 12 12 7 M 19 12 L 21.5 12 M 16.95 16.95 L 18.72 18.72 M 12 19 L 12 21.5 M 7.05 16.95 "
          "L 5.28 18.72 M 5 12 L 2.5 12 M 7.05 7.05 L 5.28 5.28 M 12 5 L 12 2.5 M 16.95 7.05 L 18.72 5.28"}},
        {{"user", "person"}, {"O 12 8 4 M 4 21 C 4 16.5 7.5 14 12 14 C 16.5 14 20 16.5 20 21"}},
        {{"users", "people"},
         {"O 9 8 3.5 M 2.5 20 C 2.5 16 5.5 14 9 14 C 12.5 14 15.5 16 15.5 20 M 16 4.6 C 17.6 5 18.6 6.4 18.6 8 "
          "C 18.6 9.6 17.6 11 16 11.4 M 18 14.2 C 20.2 14.8 21.5 16.8 21.5 20"}},
        {{"user-plus"},
         {"O 9 8 4 M 2 21 C 2 16.5 5 14 9 14 C 13 14 16 16.5 16 21 M 19 8 L 19 14 M 16 11 L 22 11"}},
        {{"mail", "email", "envelope"}, {"R 3 5 18 14 2 M 3 7 L 12 13 L 21 7"}},
        {{"phone"},
         {"M 6 3 L 9 3 L 10.5 7.5 L 8.5 9 C 9.5 11.5 12.5 14.5 15 15.5 L 16.5 13.5 L 21 15 L 21 18 C 21 19.7 "
          "19.7 21 18 21 C 10 21 3 14 3 6 C 3 4.3 4.3 3 6 3 Z"}},
        {{"calendar", "calendar-days", "date"}, {"R 3 5 18 16 2 M 3 10 L 21 10 M 8 3 L 8 7 M 16 3 L 16 7"}},
        {{"clock", "time"}, {"O 12 12 9 M 12 7 L 12 12 L 15.5 14"}},
        {{"star"},
         {"M 12 3 L 14.35 9.26 L 21.03 9.56 L 15.8 13.74 L 17.59 20.19 L 12 16.5 L 6.41 20.19 L 8.2 13.74 "
          "L 2.97 9.56 L 9.65 9.26 Z"}},
        {{"heart"},
         {"M 12 20 C 12 20 3 14.5 3 8.5 C 3 5.5 5.3 3.5 8 3.5 C 9.8 3.5 11.2 4.5 12 6 C 12.8 4.5 14.2 3.5 16 3.5 "
          "C 18.7 3.5 21 5.5 21 8.5 C 21 14.5 12 20 12 20 Z"}},
        {{"bell", "notification"},
         {"M 6 16 L 6 10 C 6 6.7 8.7 4 12 4 C 15.3 4 18 6.7 18 10 L 18 16 L 20 18 L 4 18 Z M 10 21 L 14 21"}},
        {{"bookmark"}, {"M 6 3 L 18 3 L 18 21 L 12 17 L 6 21 Z"}},
        {{"tag", "label"}, {"M 3 3 L 11 3 L 21 13 L 13 21 L 3 11 Z D 7.5 7.5 1.3"}},
        {{"map-pin", "location", "pin"},
         {"M 12 21 C 12 21 5 14.5 5 9.5 C 5 5.4 8.1 2.5 12 2.5 C 15.9 2.5 19 5.4 19 9.5 C 19 14.5 12 21 12 21 Z "
          "O 12 9.5 2.5"}},
        {{"globe", "world", "earth"},
         {"O 12 12 9 M 3 12 L 21 12 M 12 3 C 9.5 5.5 8.5 8.7 8.5 12 C 8.5 15.3 9.5 18.5 12 21 M 12 3 C 14.5 5.5 "
          "15.5 8.7 15.5 12 C 15.5 15.3 14.5 18.5 12 21"}},
        {{"link", "link-2"},
         {"M 10 14 C 11.5 15.5 13.8 15.5 15.2 14 L 18.5 10.7 C 20 9.2 20 6.8 18.5 5.4 C 17.1 3.9 14.7 3.9 13.3 5.4 "
          "L 12 6.6 M 14 10 C 12.5 8.5 10.2 8.5 8.8 10 L 5.5 13.3 C 4 14.8 4 17.2 5.5 18.6 C 6.9 20.1 9.3 20.1 "
          "10.7 18.6 L 12 17.4"}},
        {{"external-link", "square-arrow-out-up-right"},
         {"M 14 4 L 20 4 L 20 10 M 20 4 L 11 13 M 18 14 L 18 19 C 18 19.6 17.6 20 17 20 L 5 20 C 4.4 20 4 19.6 4 19 "
          "L 4 7 C 4 6.4 4.4 6 5 6 L 10 6"}},
        {{"download"}, {"M 12 3 L 12 15 M 7 10 L 12 15 L 17 10 M 4 17 L 4 20 L 20 20 L 20 17"}},
        {{"upload"}, {"M 12 15 L 12 3 M 7 8 L 12 3 L 17 8 M 4 17 L 4 20 L 20 20 L 20 17"}},
        {{"share", "share-2"},
         {"O 18 5 2.5 O 6 12 2.5 O 18 19 2.5 M 8.2 10.8 L 15.8 6.2 M 8.2 13.2 L 15.8 17.8"}},
        {{"pencil", "edit", "edit-2", "pen", "square-pen"},
         {"M 16.5 3.5 L 20.5 7.5 L 8 20 L 3.5 20.5 L 4 16 Z M 14 6 L 18 10"}},
        {{"trash", "trash-2", "delete"},
         {"M 4 6 L 20 6 M 9 6 L 9 4 L 15 4 L 15 6 M 6 6 L 7 20 L 17 20 L 18 6 M 10 10 L 10 16 M 14 10 L 14 16"}},
        {{"copy"},
         {"R 8 8 13 13 2 M 5 16 L 4.5 16 C 3.7 16 3 15.3 3 14.5 L 3 4.5 C 3 3.7 3.7 3 4.5 3 L 14.5 3 C 15.3 3 16 "
          "3.7 16 4.5 L 16 5"}},
        {{"file", "document"}, {file_outline}},
        {{"file-text"}, {file_outline, "M 8 13 L 16 13 M 8 17 L 16 17 M 8 9 L 10 9"}},
        {{"folder"},
         {"M 3 7 C 3 5.9 3.9 5 5 5 L 9 5 L 11 7 L 19 7 C 20.1 7 21 7.9 21 9 L 21 18 C 21 19.1 20.1 20 19 20 L 5 20 "
          "C 3.9 20 3 19.1 3 18 Z"}},
        {{"image", "photo", "picture"}, {"R 3 3 18 18 2 O 9 9 2 M 21 15 L 16 10 L 5 21"}},
        {{"camera"},
         {"M 4 7 L 7.5 7 L 9 4.5 L 15 4.5 L 16.5 7 L 20 7 C 21.1 7 22 7.9 22 9 L 22 18 C 22 19.1 21.1 20 20 20 "
          "L 4 20 C 2.9 20 2 19.1 2 18 L 2 9 C 2 7.9 2.9 7 4 7 Z O 12 13 3.5"}},
        {{"play"}, {"M 7 4 L 19 12 L 7 20 Z"}},
        {{"pause"}, {"R 6 4 4 16 1 R 14 4 4 16 1"}},
        {{"lock"}, {"R 4 11 16 10 2 M 8 11 L 8 7 C 8 4.8 9.8 3 12 3 C 14.2 3 16 4.8 16 7 L 16 11"}},
        {{"unlock", "lock-open"}, {"R 4 11 16 10 2 M 8 11 L 8 7 C 8 4.8 9.8 3 12 3 C 13.9 3 15.4 4.3 15.9 6"}},
        {{"eye", "view"}, {eye_outline}},
        {{"eye-off", "hide"}, {eye_outline, "M 3 3 L 21 21"}},
        {{"filter", "funnel"}, {"M 3 4 L 21 4 L 14 12.5 L 14 19 L 10 21 L 10 12.5 Z"}},
        {{"menu"}, {"M 4 6 L 20 6 M 4 12 L 20 12 M 4 18 L 20 18"}},
        {{"more-horizontal", "ellipsis"}, {"D 5 12 1.6 D 12 12 1.6 D 19 12 1.6"}},
        {{"more-vertical", "ellipsis-vertical"}, {"D 12 5 1.6 D 12 12 1.6 D 12 19 1.6"}},
        {{"arrow-right"}, {"M 5 12 L 19 12 M 13 6 L 19 12 L 13 18"}},
        {{"arrow-left"}, {"M 19 12 L 5 12 M 11 6 L 5 12 L 11 18"}},
        {{"arrow-up"}, {"M 12 19 L 12 5 M 6 11 L 12 5 L 18 11"}},
        {{"arrow-down"}, {"M 12 5 L 12 19 M 6 13 L 12 19 L 18 13"}},
        {{"chevron-right"}, {"M 9 6 L 15 12 L 9 18"}},
        {{"chevron-left"}, {"M 15 6 L 9 12 L 15 18"}},
        {{"chevron-up"}, {"M 6 15 L 12 9 L 18 15"}},
        {{"chevron-down"}, {"M 6 9 L 12 15 L 18 9"}},
        {{"refresh-cw", "refresh", "rotate-cw", "refresh-ccw"},
         {"A 12 12 8 200 340 M 20 4 L 19.5 9.3 L 14.5 8.5 A 12 12 8 20 160 M 4 20 L 4.5 14.7 L 9.5 15.5"}},
        {{"info", "circle-info"}, {"O 12 12 9 M 12 11 L 12 16 D 12 7.8 1.2"}},
        {{"alert-triangle", "triangle-alert", "warning"}, {"M 12 3.5 L 21.5 20 L 2.5 20 Z M 12 9.5 L 12 14 D 12 17 1.2"}},
        {{"alert-circle", "circle-alert", "error"}, {"O 12 12 9 M 12 7.5 L 12 13 D 12 16.3 1.2"}},
        {{"help-circle", "circle-help", "help", "question"},
         {"O 12 12 9 M 9.3 9.3 C 9.6 7.9 10.7 7 12.1 7 C 13.7 7 14.9 8.1 14.9 9.6 C 14.9 11.6 12 12 12 14 "
          "D 12 17 1.2"}},
        {{"check-circle", "circle-check", "check-circle-2", "circle-check-big", "success"},
         {"O 12 12 9 M 8 12.3 L 10.8 15 L 16 9.5"}},
        {{"x-circle", "circle-x"}, {"O 12 12 9 M 9 9 L 15 15 M 15 9 L 9 15"}},
        {{"shopping-cart", "cart"},
         {"M 2 3 L 5 3 L 7.5 15 L 18.5 15 L 21 7 L 6 7 O 9 19.5 1.5 O 17 19.5 1.5"}},
        {{"shopping-bag", "bag"},
         {"M 6 2 L 3 6 L 3 20 C 3 21.1 3.9 22 5 22 L 19 22 C 20.1 22 21 21.1 21 20 L 21 6 L 18 2 Z M 3 6 L 21 6 "
          "M 16 10 C 16 12.2 14.2 14 12 14 C 9.8 14 8 12.2 8 10"}},
        {{"credit-card", "card", "payment"}, {"R 2 5 20 14 2 M 2 10 L 22 10 M 6 15 L 10 15"}},
        {{"dollar-sign", "dollar", "money"},
         {"M 12 2 L 12 22 M 17 5.5 L 9.5 5.5 C 7.6 5.5 6 7 6 8.75 C 6 10.5 7.6 12 9.5 12 L 14.5 12 C 16.4 12 18 "
          "13.5 18 15.25 C 18 17 16.4 18.5 14.5 18.5 L 6 18.5"}},
        {{"wallet"},
         {"M 19 7 L 19 4 C 19 3.4 18.6 3 18 3 L 5 3 C 3.9 3 3 3.9 3 5 C 3 6.1 3.9 7 5 7 L 20 7 C 20.6 7 21 7.4 "
          "21 8 L 21 20 C 21 20.6 20.6 21 20 21 L 5 21 C 3.9 21 3 20.1 3 19 L 3 5 M 21 12 L 17 12 C 15.9 12 15 "
          "12.9 15 14 C 15 15.1 15.9 16 17 16 L 21 16"}},
        {{"landmark", "bank"},
         {"M 3 22 L 21 22 M 6 18 L 6 11 M 10 18 L 10 11 M 14 18 L 14 11 M 18 18 L 18 11 M 12 2 L 20 7 L 4 7 Z"}},
        {{"percent"}, {"M 19 5 L 5 19 O 6.5 6.5 2.5 O 17.5 17.5 2.5"}},
        {{"trending-up"}, {"M 2 17 L 9 10 L 13 14 L 22 5 M 16 5 L 22 5 L 22 11"}},
        {{"trending-down"}, {"M 2 7 L 9 14 L 13 10 L 22 19 M 16 19 L 22 19 L 22 13"}},
        {{"bar-chart", "bar-chart-2", "bar-chart-3", "chart-bar", "chart-column", "chart"},
         {"M 3 3 L 3 21 L 21 21 M 8 17 L 8 12 M 13 17 L 13 7 M 18 17 L 18 10"}},
        {{"pie-chart", "chart-pie"}, {"O 12 12 9 M 12 3 L 12 12 L 20.16 15.8"}},
        {{"activity", "pulse"}, {"M 2 12 L 6 12 L 9 4 L 15 20 L 18 12 L 22 12"}},
        {{"zap", "bolt", "lightning"}, {"M 13 2 L 4 14 L 11 14 L 10 22 L 20 10 L 13 10 Z"}},
        {{"sun", "light"},
         {"O 12 12 4 M 12 2 L 12 4 M 12 20 L 12 22 M 4.9 4.9 L 6.3 6.3 M 17.7 17.7 L 19.1 19.1 M 2 12 L 4 12 "
          "M 20 12 L 22 12 M 4.9 19.1 L 6.3 17.7 M 17.7 6.3 L 19.1 4.9"}},
        {{"moon", "dark"},
         {"M 20 14.5 C 18.9 15 17.6 15.3 16.3 15.3 C 11.4 15.3 7.5 11.4 7.5 6.5 C 7.5 5.2 7.8 3.9 8.3 2.8 C 5.1 "
          "4.2 3 7.4 3 11 C 3 16 7 20 12 20 C 15.7 20 18.8 17.7 20 14.5 Z"}},
        {{"cloud", "weather"},
         {"M 7 19 C 4.2 19 2 16.8 2 14 C 2 11.5 3.9 9.4 6.3 9.1 C 7.2 6.1 9.9 4 13 4 C 16.9 4 20 7.1 20 11 C 21.2 "
          "11.7 22 13 22 14.5 C 22 17 20 19 17.5 19 Z"}},
        {{"droplet", "water"},
         {"M 12 2.7 L 17.7 8.4 C 20.8 11.5 20.8 16.6 17.7 19.7 C 14.5 22.8 9.5 22.8 6.3 19.7 C 3.2 16.6 3.2 11.5 "
          "6.3 8.4 Z"}},
        {{"thermometer", "temperature"},
         {"M 14 14.8 L 14 4 C 14 2.9 13.1 2 12 2 C 10.9 2 10 2.9 10 4 L 10 14.8 C 8.8 15.5 8 16.7 8 18 C 8 20.2 9.8 "
          "22 12 22 C 14.2 22 16 20.2 16 18 C 16 16.7 15.2 15.5 14 14.8 Z"}},
        {{"message-square", "message", "comment", "chat"},
         {"M 5 4 L 20 4 C 21.1 4 22 4.9 22 6 L 22 15 C 22 16.1 21.1 17 20 17 L 8 17 L 3 21 L 3 6 C 3 4.9 3.9 4 5 4 Z"}},
        {{"message-circle"},
         {"M 7.9 20 C 9.2 20.6 10.6 21 12 21 C 17 21 21 17 21 12 C 21 7 17 3 12 3 C 7 3 3 7 3 12 C 3 13.5 3.4 15 4 "
          "16.2 L 3 21 Z"}},
        {{"send"}, {"M 22 2 L 11 13 M 22 2 L 15 22 L 11 13 L 2 9 Z"}},
        {{"thumbs-up", "like"},
         {"M 7 10 L 7 21 M 7 10 L 11 2.5 C 12.7 2.5 14 3.8 14 5.5 L 14 9 L 19.5 9 C 20.6 9 21.5 10 21.3 11.1 L 20 "
          "19.3 C 19.8 20.3 19 21 18 21 L 3 21 L 3 10 Z"}},
        {{"smile", "happy"},
         {"O 12 12 9 M 8 14 C 8 14 9.5 16 12 16 C 14.5 16 16 14 16 14 D 9 9.5 1.2 D 15 9.5 1.2"}},
        {{"gift"},
         {"R 3 8 18 4 1 M 12 8 L 12 21 M 5 12 L 5 21 L 19 21 L 19 12 M 12 8 C 12 8 10.5 3 8 3 C 6.6 3 5.5 4.1 5.5 "
          "5.5 C 5.5 6.9 6.6 8 8 8 M 12 8 C 12 8 13.5 3 16 3 C 17.4 3 18.5 4.1 18.5 5.5 C 18.5 6.9 17.4 8 16 8"}},
        {{"package", "box"},
         {"M 12 2.5 L 21 7 L 21 17 L 12 21.5 L 3 17 L 3 7 Z M 3 7 L 12 11.5 L 21 7 M 12 11.5 L 12 21.5 M 7.5 4.75 "
          "L 16.5 9.25"}},
        {{"truck", "shipping", "delivery"},
         {"M 2 5 L 14 5 L 14 16 L 2 16 Z M 14 9 L 18.5 9 L 22 12.5 L 22 16 L 14 16 O 6.5 18.5 2 O 17.5 18.5 2"}},
        {{"coffee"},
         {"M 17 8 L 18 8 C 19.7 8 21 9.3 21 11 C 21 12.7 19.7 14 18 14 L 17 14 M 3 8 L 17 8 L 17 17 C 17 19.2 15.2 "
          "21 13 21 L 7 21 C 4.8 21 3 19.2 3 17 Z M 6 2 L 6 4 M 10 2 L 10 4 M 14 2 L 14 4"}},
        {{"utensils", "food", "restaurant"},
         {"M 3 2 L 3 9 C 3 10.1 3.9 11 5 11 L 7 11 C 8.1 11 9 10.1 9 9 L 9 2 M 6 2 L 6 22 M 19 15 L 19 2 C 16.2 2 "
          "15 4.8 15 8 L 15 14 C 15 14.6 15.4 15 16 15 L 19 15 L 19 22"}},
        {{"book"},
         {"M 4 19.5 C 4 18.1 5.1 17 6.5 17 L 20 17 L 20 2 L 6.5 2 C 5.1 2 4 3.1 4 4.5 Z M 4 19.5 C 4 20.9 5.1 22 "
          "6.5 22 L 20 22 L 20 17"}},
        {{"book-open", "read"},
         {"M 2 4 L 8 4 C 10.2 4 12 5.8 12 8 L 12 21 C 12 19.3 10.7 18 9 18 L 2 18 Z M 22 4 L 16 4 C 13.8 4 12 5.8 "
          "12 8 L 12 21 C 12 19.3 13.3 18 15 18 L 22 18 Z"}},
        {{"graduation-cap", "school", "education"},
         {"M 22 10 L 12 5 L 2 10 L 12 15 Z M 6 12 L 6 17 C 6 17 8.5 19 12 19 C 15.5 19 18 17 18 17 L 18 12 M 22 10 "
          "L 22 16"}},
        {{"briefcase", "work"},
         {"R 2 7 20 14 2 M 16 7 L 16 5 C 16 3.9 15.1 3 14 3 L 10 3 C 8.9 3 8 3.9 8 5 L 8 7 M 2 13 L 22 13"}},
        {{"building", "building-2", "office"},
         {"R 4 2 16 20 2 M 9.5 22 L 9.5 18 L 14.5 18 L 14.5 22 D 9 7 1 D 15 7 1 D 9 10.5 1 D 15 10.5 1 D 9 14 1 "
          "D 15 14 1"}},
        {{"award", "medal"}, {"O 12 9 6 M 8.5 13.9 L 7 22 L 12 19 L 17 22 L 15.5 13.9"}},
        {{"flag"},
         {"M 4 22 L 4 3 M 4 15 C 4 15 5 14 8 14 C 11 14 13 16 16 16 C 19 16 20 15 20 15 L 20 3 C 20 3 19 4 16 4 "
          "C 13 4 11 2 8 2 C 5 2 4 3 4 3"}},
        {{"target", "goal"}, {"O 12 12 9 O 12 12 5.5 O 12 12 2"}},
        {{"lightbulb", "idea"},
         {"M 9 18 L 15 18 M 10 22 L 14 22 M 9 14 L 9 18 M 15 14 L 15 18 M 15 14 C 15.2 13 15.7 12.3 16.5 11.5 C 17.5 "
          "10.6 18 9.3 18 8 C 18 4.7 15.3 2 12 2 C 8.7 2 6 4.7 6 8 C 6 9.3 6.5 10.6 7.5 11.5 C 8.3 12.3 8.8 13 9 14"}},
        {{"sparkles", "sparkle", "magic"},
         {"M 12 3 L 13.6 8.4 L 19 10 L 13.6 11.6 L 12 17 L 10.4 11.6 L 5 10 L 10.4 8.4 Z M 19 15 L 19.7 17.3 L 22 "
          "18 L 19.7 18.7 L 19 21 L 18.3 18.7 L 16 18 L 18.3 17.3 Z"}},
        {{"shield", "security"}, {shield_outline}},
        {{"shield-check"}, {shield_outline, "M 9 12 L 11 14 L 15 10"}},
        {{"key"}, {"O 7.5 15.5 4.5 M 10.7 12.3 L 21 2 M 16 7 L 19 10 M 18.5 4.5 L 21 7"}},
        {{"log-out", "logout", "sign-out"},
         {"M 9 21 L 5 21 C 3.9 21 3 20.1 3 19 L 3 5 C 3 3.9 3.9 3 5 3 L 9 3 M 16 17 L 21 12 L 16 7 M 21 12 L 9 12"}},
        {{"log-in", "login", "sign-in"},
         {"M 15 3 L 19 3 C 20.1 3 21 3.9 21 5 L 21 19 C 21 20.1 20.1 21 19 21 L 15 21 M 10 17 L 15 12 L 10 7 M 15 12 "
          "L 3 12"}},
        {{"list"}, {"M 8 6 L 21 6 M 8 12 L 21 12 M 8 18 L 21 18 D 3.5 6 1.2 D 3.5 12 1.2 D 3.5 18 1.2"}},
        {{"type"}, {"M 4 7 L 4 4 L 20 4 L 20 7 M 9 20 L 15 20 M 12 4 L 12 20"}},
        {{"grid", "layout-grid", "grid-2x2"}, {"R 3 3 7 7 1 R 14 3 7 7 1 R 3 14 7 7 1 R 14 14 7 7 1"}},
        {{"save"},
         {"M 19 21 L 5 21 C 3.9 21 3 20.1 3 19 L 3 5 C 3 3.9 3.9 3 5 3 L 16 3 L 21 8 L 21 19 C 21 20.1 20.1 21 19 "
          "21 Z M 17 21 L 17 13 L 7 13 L 7 21 M 7 3 L 7 8 L 15 8"}},
        {{"clipboard"},
         {"R 8 2 8 4 1 M 16 4 L 18 4 C 19.1 4 20 4.9 20 6 L 20 20 C 20 21.1 19.1 22 18 22 L 6 22 C 4.9 22 4 21.1 "
          "4 20 L 4 6 C 4 4.9 4.9 4 6 4 L 8 4"}},
        {{"undo", "undo-2"}, {"M 3 7 L 3 13 L 9 13 M 3 13 C 5 9 8.5 7 12.5 7 C 17.2 7 21 10.8 21 15.5"}},
        {{"redo", "redo-2"}, {"M 21 7 L 21 13 L 15 13 M 21 13 C 19 9 15.5 7 11.5 7 C 6.8 7 3 10.8 3 15.5"}},
        {{"code", "code-2"}, {"M 16 18 L 22 12 L 16 6 M 8 6 L 2 12 L 8 18"}},
        {{"terminal"}, {"M 4 17 L 10 11 L 4 5 M 12 19 L 20 19"}},
        {{"database"},
         {"E 12 5 9 3 M 3 5 L 3 19 C 3 20.7 7 22 12 22 C 17 22 21 20.7 21 19 L 21 5 M 3 12 C 3 13.7 7 15 12 15 C 17 "
          "15 21 13.7 21 12"}},
        {{"server"}, {"R 2 3 20 8 2 R 2 13 20 8 2 D 6 7 1.1 D 6 17 1.1"}},
        {{"wifi"},
         {"M 5 12.5 C 8.9 9.2 15.1 9.2 19 12.5 M 2 8.8 C 7.7 3.9 16.3 3.9 22 8.8 M 8.5 16 C 10.5 14.4 13.5 14.4 "
          "15.5 16 D 12 19.5 1.3"}},
        {{"battery"}, {"R 2 7 17 10 2 M 22 11 L 22 13"}},
        {{"mic", "microphone"},
         {"R 9 2 6 12 3 M 19 10 L 19 12 C 19 15.9 15.9 19 12 19 C 8.1 19 5 15.9 5 12 L 5 10 M 12 19 L 12 22"}},
        {{"video"}, {"R 2 6 14 12 2 M 16 10.5 L 22 7 L 22 17 L 16 13.5"}},
        {{"music"}, {"M 9 18 L 9 5 L 21 3 L 21 16 O 6 18 3 O 18 16 3"}},
        {{"volume-2", "volume", "sound"},
         {"M 11 5 L 6 9 L 2 9 L 2 15 L 6 15 L 11 19 Z M 15.5 8.5 C 17.5 10.5 17.5 13.5 15.5 15.5 M 19 5 C 22.9 8.9 "
          "22.9 15.1 19 19"}},
        {{"printer", "print"},
         {"M 6 9 L 6 2 L 18 2 L 18 9 M 6 18 L 4 18 C 2.9 18 2 17.1 2 16 L 2 11 C 2 9.9 2.9 9 4 9 L 20 9 C 21.1 9 22 "
          "9.9 22 11 L 22 16 C 22 17.1 21.1 18 20 18 L 18 18 R 6 14 12 8 0"}},
        {{"hash"}, {"M 4 9 L 20 9 M 4 15 L 20 15 M 10 3 L 8 21 M 16 3 L 14 21"}},
    };
    return all;
}

const std::map<std::string_view, const Icon*>& by_name() {
    static const auto index = [] {
        std::map<std::string_view, const Icon*> names;
        for (const auto& icon : icons()) {
            for (const auto name : icon.names) names.emplace(name, &icon);
        }
        return names;
    }();
    return index;
}

double radians(double degrees) { return degrees * std::numbers::pi / 180.0; }

// Strokes and fills one icon's parts on a context already scaled to the 24-unit grid.
void draw(wxGraphicsContext& gc, const Icon& icon, const wxColour& colour) {
    auto stroke = gc.CreatePath();
    auto fill = gc.CreatePath();
    for (const auto part : icon.parts) {
        wxStringTokenizer tokens(wxString::FromUTF8(part.data(), part.size()), " ");
        const auto number = [&tokens] {
            double value = 0;
            tokens.GetNextToken().ToCDouble(&value);
            return value;
        };
        while (tokens.HasMoreTokens()) {
            const auto command = tokens.GetNextToken();
            if (command == "M") {
                const double x = number(), y = number();
                stroke.MoveToPoint(x, y);
            } else if (command == "L") {
                const double x = number(), y = number();
                stroke.AddLineToPoint(x, y);
            } else if (command == "C") {
                const double x1 = number(), y1 = number(), x2 = number(), y2 = number(), x = number(), y = number();
                stroke.AddCurveToPoint(x1, y1, x2, y2, x, y);
            } else if (command == "Z") {
                stroke.CloseSubpath();
            } else if (command == "O") {
                const double x = number(), y = number(), r = number();
                stroke.AddCircle(x, y, r);
            } else if (command == "E") {
                const double x = number(), y = number(), rx = number(), ry = number();
                stroke.AddEllipse(x - rx, y - ry, 2 * rx, 2 * ry);
            } else if (command == "R") {
                const double x = number(), y = number(), w = number(), h = number(), r = number();
                stroke.AddRoundedRectangle(x, y, w, h, r);
            } else if (command == "A") {
                const double x = number(), y = number(), r = number(), from = number(), to = number();
                // Starting a new subpath first keeps the arc from joining the previous point.
                stroke.MoveToPoint(x + r * std::cos(radians(from)), y + r * std::sin(radians(from)));
                stroke.AddArc(x, y, r, radians(from), radians(to), true);
            } else if (command == "D") {
                const double x = number(), y = number(), r = number();
                fill.AddCircle(x, y, r);
            }
        }
    }
    gc.SetPen(gc.CreatePen(wxGraphicsPenInfo(colour).Width(2.0).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
    gc.SetBrush(*wxTRANSPARENT_BRUSH);
    gc.StrokePath(stroke);
    gc.SetPen(*wxTRANSPARENT_PEN);
    gc.SetBrush(wxBrush(colour));
    gc.FillPath(fill);
}

wxBitmap render(const Icon& icon, int pixels, const wxColour& colour, double scale) {
    wxImage image(pixels, pixels);
    image.InitAlpha();
    std::fill_n(image.GetAlpha(), pixels * pixels, static_cast<unsigned char>(0));
    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(image));
        if (!gc) return {};
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->Scale(pixels / 24.0, pixels / 24.0);
        draw(*gc, icon, colour);
    }
    wxBitmap bitmap(image);
    if (scale != 1.0) bitmap.SetScaleFactor(scale);
    return bitmap;
}

} // namespace

wxBitmapBundle vector_icon(const wxString& name, int size, const wxColour& colour) {
    const auto key = name.Lower().utf8_string();
    const auto found = by_name().find(key);
    if (found == by_name().end() || size <= 0 || size > 512) return {};
    // Two resolutions cover normal and doubled displays; the bundle scales between them.
    wxVector<wxBitmap> bitmaps;
    for (const double scale : {1.0, 2.0}) {
        if (auto bitmap = render(*found->second, static_cast<int>(size * scale), colour, scale); bitmap.IsOk()) {
            bitmaps.push_back(bitmap);
        }
    }
    return bitmaps.empty() ? wxBitmapBundle{} : wxBitmapBundle::FromBitmaps(bitmaps);
}

std::size_t vector_icon_count() { return by_name().size(); }

} // namespace openui::wx::detail
