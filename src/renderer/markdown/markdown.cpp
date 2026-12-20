#include "markdown/markdown.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <optional>
#include <string>

namespace openui::wx::detail {
namespace {

constexpr std::size_t inline_limit = 1024;
constexpr std::size_t format_limit = 512;
constexpr int nesting_limit = 8;
constexpr std::size_t container_limit = 32;
constexpr std::size_t column_limit = 64;
// Each table cell is a native label, so a table stops taking rows past this many cells.
constexpr std::size_t table_cell_limit = 1024;

bool space(char c) { return c == ' ' || c == '\t'; }
bool blank(std::string_view text) { return std::all_of(text.begin(), text.end(), space); }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool alnum(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }
bool punctuation(char c) { return c >= 33 && c <= 126 && std::ispunct(static_cast<unsigned char>(c)) != 0; }

std::string_view trim(std::string_view text) {
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

std::string_view trim_leading(std::string_view text) {
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    return text;
}

bool starts_with_icase(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) return false;
    return std::equal(prefix.begin(), prefix.end(), text.begin(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}

bool web_link(std::string_view url) { return starts_with_icase(url, "http://") || starts_with_icase(url, "https://"); }

// ---------------------------------------------------------------------------------------
// Inline content

void add(MarkdownInline& out, std::string_view text, unsigned format, std::string_view link) {
    if (text.empty()) return;
    if (!out.empty() && out.back().format == format && out.back().link == link) {
        out.back().text.append(text);
    } else {
        out.push_back({std::string(text), format, std::string(link)});
    }
}

// The closing delimiter for an emphasis or strikethrough run: a run of the same length, not
// after a space or an escape, and for underscores not inside a word.
std::size_t closing(std::string_view text, std::string_view token, std::size_t start) {
    const char marker = token.front();
    for (auto position = text.find(marker, start); position != std::string_view::npos;) {
        const auto end = std::min(text.find_first_not_of(marker, position), text.size());
        const char before = text[position - 1];
        const bool after_word = position > start && !space(before) && before != '\n' && before != '\\';
        const bool word_follows = marker == '_' && end < text.size() && alnum(text[end]);
        if (end - position == token.size() && after_word && !word_follows) return position;
        position = end < text.size() ? text.find(marker, end) : std::string_view::npos;
    }
    return std::string_view::npos;
}

// The start of the next bare web address at or after `from`, at a word boundary.
std::size_t next_address(std::string_view text, std::size_t from) {
    for (auto i = from; i < text.size(); ++i) {
        if (text[i] != 'h' && text[i] != 'H') continue;
        if (i > 0 && !space(text[i - 1]) && text[i - 1] != '\n'
            && std::string_view("*_~(").find(text[i - 1]) == std::string_view::npos) {
            continue;
        }
        if (web_link(text.substr(i))) return i;
    }
    return std::string_view::npos;
}

// The length of a bare web address at the start of `text`, without trailing punctuation or an
// unbalanced closing parenthesis, as GitHub's autolink extension reads it. Zero when the text
// holds no address after the scheme.
std::size_t address_length(std::string_view text) {
    std::size_t end = 0;
    while (end < text.size() && !space(text[end]) && text[end] != '\n' && text[end] != '<') ++end;
    while (end > 0) {
        const char last = text[end - 1];
        if (std::string_view("?!.,:*_~'\"").find(last) != std::string_view::npos) {
            --end;
        } else if (last == ')') {
            const auto body = text.substr(0, end);
            if (std::count(body.begin(), body.end(), ')') <= std::count(body.begin(), body.end(), '(')) break;
            --end;
        } else {
            break;
        }
    }
    const auto scheme = text.find("://");
    return scheme != std::string_view::npos && end > scheme + 3 ? end : 0;
}

// The `]` that closes a link label opened at text[0], with brackets inside it balanced.
std::size_t link_label_end(std::string_view text) {
    int depth = 0;
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (text[i] == '\\')
            ++i;
        else if (text[i] == '[')
            ++depth;
        else if (text[i] == ']' && depth-- == 0)
            return i;
    }
    return std::string_view::npos;
}

// The `)` that ends a link destination starting at `from`, with parentheses inside it balanced.
std::size_t link_destination_end(std::string_view text, std::size_t from) {
    int depth = 0;
    for (auto i = from; i < text.size(); ++i) {
        if (text[i] == '\\')
            ++i;
        else if (text[i] == '\n')
            return std::string_view::npos;
        else if (text[i] == '(')
            ++depth;
        else if (text[i] == ')' && depth-- == 0)
            return i;
    }
    return std::string_view::npos;
}

class InlineParser {
public:
    InlineParser(MarkdownOptions options, std::size_t& formats) : options_(options), formats_(formats) {}

    MarkdownInline parse(std::string_view text) {
        MarkdownInline out;
        run(out, text, md_plain, {}, 0);
        return out;
    }

private:
    void run(MarkdownInline& out, std::string_view text, unsigned base, std::string_view link, int nesting);
    bool code_span(MarkdownInline& out, std::string_view rest, unsigned base, std::string_view link, std::size_t& used);

    MarkdownOptions options_;
    std::size_t& formats_;
};

// A run of backticks closes only on a run of the same length. Line breaks read as spaces, and
// one space is trimmed from each end when both are there, as CommonMark specifies.
bool InlineParser::code_span(MarkdownInline& out, std::string_view rest, unsigned base, std::string_view link,
                             std::size_t& used) {
    const auto run_length = std::min(rest.find_first_not_of('`'), rest.size());
    for (auto position = rest.find('`', run_length); position != std::string_view::npos;) {
        const auto end = std::min(rest.find_first_not_of('`', position), rest.size());
        if (end - position == run_length) {
            std::string content(rest.substr(run_length, position - run_length));
            std::replace(content.begin(), content.end(), '\n', ' ');
            if (content.size() >= 2 && content.front() == ' ' && content.back() == ' ' && !blank(content)) {
                content = content.substr(1, content.size() - 2);
            }
            add(out, content, base | md_code, link);
            used = end;
            return true;
        }
        position = end < rest.size() ? rest.find('`', end) : std::string_view::npos;
    }
    add(out, rest.substr(0, run_length), base, link);
    used = run_length;
    return false;
}

void InlineParser::run(MarkdownInline& out, std::string_view text, unsigned base, std::string_view link, int nesting) {
    const bool addresses = options_.gfm && link.empty();
    auto address = addresses ? next_address(text, 0) : std::string_view::npos;
    for (std::size_t i = 0; i < text.size();) {
        if (address < i) address = next_address(text, i);
        if (formats_ >= format_limit) {
            add(out, text.substr(i), base, link);
            return;
        }
        if (text[i] == '\\' && i + 1 < text.size() && punctuation(text[i + 1])) {
            add(out, text.substr(i + 1, 1), base, link);
            i += 2;
            continue;
        }
        const auto rest = text.substr(i, std::min(inline_limit, text.size() - i));
        if (rest.front() == '`') {
            std::size_t used = 0;
            if (code_span(out, rest, base, link, used)) ++formats_;
            i += used;
            continue;
        }
        if (rest.front() == '[' && link.empty() && (i == 0 || text[i - 1] != '!')) {
            const auto middle = link_label_end(rest);
            const auto end = middle == std::string_view::npos || middle + 1 >= rest.size() || rest[middle + 1] != '('
                ? std::string_view::npos
                : link_destination_end(rest, middle + 2);
            if (end != std::string_view::npos && middle > 1) {
                const auto label = rest.substr(1, middle - 1);
                auto destination = trim(rest.substr(middle + 2, end - middle - 2));
                if (destination.size() >= 2 && destination.front() == '<' && destination.back() == '>') {
                    destination = destination.substr(1, destination.size() - 2);
                } else {
                    destination = destination.substr(0, std::min(destination.find(' '), destination.size()));
                }
                ++formats_;
                if (web_link(destination)) {
                    // The host decides whether to open it; the renderer only reports the click.
                    run(out, label, base | md_link, destination, nesting + 1);
                } else {
                    // Other schemes stay inert, with the address visible.
                    run(out, label, base, link, nesting + 1);
                    add(out, " (", base, link);
                    add(out, destination, base, link);
                    add(out, ")", base, link);
                }
                i += end + 1;
                continue;
            }
        }
        if (rest.front() == '<') {
            const auto close = rest.find('>');
            const auto inside = close == std::string_view::npos ? std::string_view{} : rest.substr(1, close - 1);
            const auto colon = inside.find(':');
            const bool autolink = colon != std::string_view::npos && colon >= 2
                && std::isalpha(static_cast<unsigned char>(inside.front()))
                && inside.find_first_of(" \t\n<") == std::string_view::npos;
            if (autolink) {
                ++formats_;
                if (web_link(inside) && link.empty())
                    add(out, inside, base | md_link, inside);
                else
                    add(out, inside, base, link);
                i += close + 1;
                continue;
            }
        }
        if (address == i) {
            if (const auto length = address_length(rest); length > 0) {
                ++formats_;
                add(out, rest.substr(0, length), base | md_link, rest.substr(0, length));
                i += length;
                continue;
            }
        }
        std::string_view token;
        unsigned format = md_plain;
        if (nesting < nesting_limit && (rest.front() == '*' || rest.front() == '_')) {
            const bool in_word = rest.front() == '_' && i > 0 && alnum(text[i - 1]);
            const auto marker = rest.front();
            const auto run_length = rest.find_first_not_of(marker);
            if (!in_word && run_length != std::string_view::npos && run_length <= 3 && !space(rest[run_length])
                && rest[run_length] != '\n') {
                token = rest.substr(0, run_length);
                format = run_length == 3 ? md_bold | md_italic : (run_length == 2 ? md_bold : md_italic);
            }
        } else if (nesting < nesting_limit && options_.gfm && rest.starts_with("~~") && !rest.starts_with("~~~")
                   && rest.size() > 2 && !space(rest[2])) {
            token = rest.substr(0, 2);
            format = md_strike;
        }
        if (!token.empty()) {
            const auto end = closing(rest, token, token.size());
            if (end != std::string_view::npos) {
                ++formats_;
                run(out, rest.substr(token.size(), end - token.size()), base | format, link, nesting + 1);
                i += end + token.size();
            } else {
                // A run that never closes stays literal as a whole.
                add(out, token, base, link);
                i += token.size();
            }
            continue;
        }
        // Copy complete runs of ordinary text together. ASCII punctuation and the start of a
        // web address are the only possible openings.
        auto next = text.find_first_of("\\[`*_~<", i + 1);
        if (address == i) address = next_address(text, i + 1);
        next = std::min(next, address);
        const auto stop = next == std::string_view::npos ? text.size() : next;
        add(out, text.substr(i, stop - i), base, link);
        i = stop;
    }
}

// ---------------------------------------------------------------------------------------
// Blocks

struct Indent {
    int columns = 0;
    std::size_t bytes = 0;
};

// Leading indentation, with a tab reaching the next stop of four columns.
Indent indent_of(std::string_view text) {
    Indent result;
    while (result.bytes < text.size() && space(text[result.bytes])) {
        result.columns += text[result.bytes] == '\t' ? 4 - result.columns % 4 : 1;
        ++result.bytes;
    }
    return result;
}

std::string_view strip_indent(std::string_view text, int columns) {
    int used = 0;
    std::size_t i = 0;
    while (i < text.size() && used < columns && space(text[i])) {
        used += text[i] == '\t' ? 4 - used % 4 : 1;
        ++i;
    }
    return text.substr(i);
}

bool thematic_break(std::string_view text) {
    if (text.empty() || std::string_view("*-_").find(text.front()) == std::string_view::npos) return false;
    const char marker = text.front();
    int count = 0;
    for (const char c : text) {
        if (c == marker)
            ++count;
        else if (!space(c))
            return false;
    }
    return count >= 3;
}

int setext_level(std::string_view text) {
    const auto line = trim(text);
    if (line.empty() || (line.front() != '=' && line.front() != '-')) return 0;
    if (line.find_first_not_of(line.front()) != std::string_view::npos) return 0;
    return line.front() == '=' ? 1 : 2;
}

struct Marker {
    bool ordered = false;
    char symbol = 0;
    int number = 0;
    std::size_t length = 0;
};

std::optional<Marker> list_marker(std::string_view text) {
    if (text.empty()) return std::nullopt;
    if (text.front() == '-' || text.front() == '+' || text.front() == '*') {
        if (text.size() > 1 && !space(text[1])) return std::nullopt;
        return Marker{false, text.front(), 0, 1};
    }
    std::size_t digits = 0;
    while (digits < text.size() && digits < 9 && digit(text[digits])) ++digits;
    if (digits == 0 || digits >= text.size() || (text[digits] != '.' && text[digits] != ')')) return std::nullopt;
    if (digits + 1 < text.size() && !space(text[digits + 1])) return std::nullopt;
    return Marker{true, text[digits], std::stoi(std::string(text.substr(0, digits))), digits + 1};
}

struct Fence {
    char marker = 0;
    std::size_t length = 0;
    std::string language;
};

std::optional<Fence> fence_open(std::string_view text) {
    if (text.empty() || (text.front() != '`' && text.front() != '~')) return std::nullopt;
    const auto length = std::min(text.find_first_not_of(text.front()), text.size());
    if (length < 3) return std::nullopt;
    const auto info = trim(text.substr(length));
    if (text.front() == '`' && info.find('`') != std::string_view::npos) return std::nullopt;
    const auto word = info.substr(0, std::min(info.find_first_of(" \t{"), info.size()));
    return Fence{text.front(), length, std::string(word)};
}

// Splits a table row on its unescaped pipes; an escaped pipe stays in its cell as a pipe.
std::vector<std::string> split_row(std::string_view line) {
    line = trim(line);
    if (!line.empty() && line.front() == '|') line.remove_prefix(1);
    if (!line.empty() && line.back() == '|' && (line.size() < 2 || line[line.size() - 2] != '\\'))
        line.remove_suffix(1);
    std::vector<std::string> cells(1);
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size() && line[i + 1] == '|') {
            cells.back() += '|';
            ++i;
        } else if (line[i] == '|') {
            cells.emplace_back();
        } else {
            cells.back() += line[i];
        }
    }
    for (auto& cell : cells) cell = std::string(trim(cell));
    return cells;
}

std::optional<std::vector<MarkdownAlign>> delimiter_row(std::string_view line) {
    if (line.find('|') == std::string_view::npos) return std::nullopt;
    std::vector<MarkdownAlign> align;
    for (const auto& cell : split_row(line)) {
        std::string_view core = cell;
        const bool left = !core.empty() && core.front() == ':';
        const bool right = core.size() > 1 && core.back() == ':';
        if (left) core.remove_prefix(1);
        if (right) core.remove_suffix(1);
        if (core.empty() || core.find_first_not_of('-') != std::string_view::npos) return std::nullopt;
        align.push_back(left && right ? MarkdownAlign::center
                            : left    ? MarkdownAlign::left
                            : right   ? MarkdownAlign::right
                                      : MarkdownAlign::none);
    }
    return align;
}

int heading_level(std::string_view text, std::string_view& content) {
    const auto count = std::min(text.find_first_not_of('#'), text.size());
    if (count == 0 || count > 6 || (count < text.size() && !space(text[count]))) return 0;
    content = trim(text.substr(count));
    // An optional closing run of #, after a space or making up the whole content.
    const auto hashes = content.find_last_not_of('#');
    if (hashes == std::string_view::npos)
        content = {};
    else if (hashes + 1 < content.size() && space(content[hashes]))
        content = trim(content.substr(0, hashes));
    return static_cast<int>(count);
}

struct Container {
    bool quote = false;
    int width = 0; // The columns an item's content is indented by.
};

struct ListState {
    bool live = false;
    bool ordered = false;
    char symbol = 0;
    int next = 0;
};

enum class Leaf { none, paragraph, fenced, indented, table };

class BlockParser {
public:
    explicit BlockParser(MarkdownOptions options) : options_(options), inline_(options, formats_) {}

    std::vector<MarkdownBlock> parse(std::string_view source) {
        for (std::size_t begin = 0; begin <= source.size();) {
            const auto end = source.find_first_of("\r\n", begin);
            const auto length = end == std::string_view::npos ? source.size() - begin : end - begin;
            line(source.substr(begin, length));
            begin = end == std::string_view::npos ? source.size() + 1 : end + 1;
            if (end != std::string_view::npos && source[end] == '\r' && begin < source.size() && source[begin] == '\n')
                ++begin;
        }
        close_leaf();
        if (formats_ >= format_limit) {
            auto& notice = blocks_.emplace_back();
            notice.spans.push_back({"[Inline Markdown formatting limit reached]", md_plain, {}});
        }
        return std::move(blocks_);
    }

private:
    void line(std::string_view raw);
    std::string_view open_containers(std::string_view rest);
    std::string_view push_item(const Marker& marker, std::string_view content);
    bool starts_block(std::string_view rest) const;
    void begin_leaf(Leaf leaf);
    void close_leaf();
    void close_containers(std::size_t keep);
    MarkdownBlock& emit(MarkdownBlock::Kind kind);
    void finish_paragraph(std::size_t count, int heading = 0);

    int depth() const {
        return static_cast<int>(
            std::count_if(containers_.begin(), containers_.end(), [](const Container& c) { return !c.quote; }));
    }
    int quotes() const { return static_cast<int>(containers_.size()) - depth(); }

    MarkdownOptions options_;
    std::size_t formats_ = 0;
    InlineParser inline_;
    std::vector<MarkdownBlock> blocks_;
    std::vector<Container> containers_;
    std::vector<ListState> lists_; // Indexed by item depth; a sibling item continues its list's numbering.
    Leaf leaf_ = Leaf::none;
    int leaf_depth_ = 0;
    int leaf_quote_ = 0;
    std::optional<std::size_t> item_;   // An item still waiting for its first paragraph.
    std::optional<std::size_t> target_; // The item the open paragraph is the text of.
    std::vector<std::string> lines_;
    Fence fence_;
    int fence_indent_ = 0;
    std::vector<std::string> code_;
    MarkdownTable table_;
    bool table_cut_ = false;
};

MarkdownBlock& BlockParser::emit(MarkdownBlock::Kind kind) {
    auto& block = blocks_.emplace_back();
    block.kind = kind;
    block.depth = leaf_ == Leaf::none ? depth() : leaf_depth_;
    block.quote = leaf_ == Leaf::none ? quotes() : leaf_quote_;
    return block;
}

void BlockParser::begin_leaf(Leaf leaf) {
    close_leaf();
    const auto level = static_cast<std::size_t>(depth());
    // A block at this depth ends any list nested deeper.
    if (lists_.size() > level + 1) lists_.resize(level + 1);
    target_ = leaf == Leaf::paragraph ? item_ : std::nullopt;
    item_.reset();
    leaf_ = leaf;
    leaf_depth_ = depth();
    leaf_quote_ = quotes();
}

// Emits the first `count` paragraph lines as a paragraph, the waiting item's text, or with a
// setext underline as a heading of that level.
void BlockParser::finish_paragraph(std::size_t count, int heading) {
    std::string joined;
    for (std::size_t i = 0; i < count; ++i) {
        std::string_view line = lines_[i];
        const bool last = i + 1 == count;
        const auto content_end = line.find_last_not_of(' ');
        const bool spaces = line.size() - (content_end + 1) >= 2;
        line = line.substr(0, content_end + 1);
        if (last) {
            joined.append(line);
            break;
        }
        std::size_t backslashes = 0;
        while (backslashes < line.size() && line[line.size() - 1 - backslashes] == '\\') ++backslashes;
        const bool escape_break = !spaces && backslashes % 2 == 1;
        if (escape_break) line.remove_suffix(1);
        joined.append(line);
        joined += spaces || escape_break || options_.breaks ? '\n' : ' ';
    }
    auto spans = inline_.parse(joined);
    if (heading) {
        auto& block = emit(MarkdownBlock::Kind::heading);
        block.level = heading;
        block.spans = std::move(spans);
    } else if (target_) {
        blocks_[*target_].spans = std::move(spans);
    } else {
        emit(MarkdownBlock::Kind::paragraph).spans = std::move(spans);
    }
    target_.reset();
}

void BlockParser::close_leaf() {
    switch (leaf_) {
    case Leaf::none: return;
    case Leaf::paragraph: finish_paragraph(lines_.size()); break;
    case Leaf::fenced:
    case Leaf::indented: {
        if (leaf_ == Leaf::indented) {
            while (!code_.empty() && blank(code_.back())) code_.pop_back();
        }
        std::string text;
        for (std::size_t i = 0; i < code_.size(); ++i) {
            if (i) text += '\n';
            text += code_[i];
        }
        auto& block = emit(MarkdownBlock::Kind::code);
        block.language = leaf_ == Leaf::fenced ? fence_.language : std::string{};
        block.code = std::move(text);
        break;
    }
    case Leaf::table:
        emit(MarkdownBlock::Kind::table).table = std::move(table_);
        if (table_cut_)
            emit(MarkdownBlock::Kind::paragraph).spans.push_back({"[Table row limit reached]", md_plain, {}});
        table_cut_ = false;
        break;
    }
    lines_.clear();
    code_.clear();
    table_ = {};
    leaf_ = Leaf::none;
}

void BlockParser::close_containers(std::size_t keep) {
    if (keep >= containers_.size()) return;
    close_leaf();
    containers_.resize(keep);
    item_.reset();
}

// Whether a line would start a block of its own rather than continue a paragraph lazily.
bool BlockParser::starts_block(std::string_view rest) const {
    const auto indent = indent_of(rest);
    if (indent.columns >= 4) return false;
    const auto text = rest.substr(indent.bytes);
    std::string_view content;
    if (text.starts_with(">") || thematic_break(text) || heading_level(text, content) || fence_open(text)) return true;
    // The paragraph is in a container this line left, so any item starts a block here.
    return list_marker(text).has_value();
}

std::string_view BlockParser::push_item(const Marker& marker, std::string_view content) {
    const auto level = static_cast<std::size_t>(depth());
    if (lists_.size() <= level) lists_.resize(level + 1);
    auto& list = lists_[level];
    int number = 0;
    if (list.live && list.ordered == marker.ordered && list.symbol == marker.symbol) {
        number = marker.ordered ? list.next++ : 0;
    } else {
        list = {true, marker.ordered, marker.symbol, marker.number + 1};
        number = marker.ordered ? marker.number : 0;
    }
    lists_.resize(level + 1);
    auto& block = emit(MarkdownBlock::Kind::item);
    block.number = number;
    if (options_.gfm && content.size() > 3 && content.front() == '[' && content[2] == ']' && space(content[3])
        && (content[1] == ' ' || content[1] == 'x' || content[1] == 'X') && !blank(content.substr(4))) {
        block.task = content[1] == ' ' ? MarkdownTask::open : MarkdownTask::done;
        content = trim_leading(content.substr(4));
    }
    item_ = blocks_.size() - 1;
    return content;
}

std::string_view BlockParser::open_containers(std::string_view rest) {
    while (containers_.size() < container_limit) {
        const auto indent = indent_of(rest);
        if (indent.columns >= 4) break;
        const auto text = rest.substr(indent.bytes);
        if (text.starts_with(">")) {
            begin_leaf(Leaf::none);
            containers_.push_back({true, 0});
            rest = text.substr(1);
            if (!rest.empty() && space(rest.front())) rest.remove_prefix(1);
            continue;
        }
        if (thematic_break(text)) break;
        const auto marker = list_marker(text);
        if (!marker) break;
        auto content = text.substr(marker->length);
        const auto gap = indent_of(content);
        const bool empty = blank(content);
        // An empty item, or an ordered one not starting at 1, cannot interrupt a paragraph.
        if (leaf_ == Leaf::paragraph && (empty || (marker->ordered && marker->number != 1))) break;
        const bool indented_code = !empty && gap.columns >= 5;
        const int width =
            indent.columns + static_cast<int>(marker->length) + (empty || indented_code ? 1 : gap.columns);
        content = empty ? std::string_view{} : indented_code ? content.substr(1) : content.substr(gap.bytes);
        close_leaf();
        containers_.push_back({false, width});
        rest = push_item(*marker, content);
    }
    return rest;
}

void BlockParser::line(std::string_view raw) {
    auto rest = raw;
    std::size_t matched = 0;
    for (; matched < containers_.size(); ++matched) {
        const auto& container = containers_[matched];
        if (container.quote) {
            const auto indent = indent_of(rest);
            if (indent.columns > 3 || indent.bytes >= rest.size() || rest[indent.bytes] != '>') break;
            rest.remove_prefix(indent.bytes + 1);
            if (!rest.empty() && space(rest.front())) rest.remove_prefix(1);
        } else if (blank(rest)) {
            rest = {};
        } else if (indent_of(rest).columns >= container.width) {
            rest = strip_indent(rest, container.width);
        } else {
            break;
        }
    }
    const bool all = matched == containers_.size();

    if (leaf_ == Leaf::fenced) {
        if (all) {
            const auto indent = indent_of(rest);
            const auto text = rest.substr(indent.bytes);
            if (indent.columns < 4 && !text.empty() && text.front() == fence_.marker) {
                const auto length = std::min(text.find_first_not_of(fence_.marker), text.size());
                if (length >= fence_.length && blank(text.substr(length))) {
                    close_leaf();
                    return;
                }
            }
            code_.emplace_back(strip_indent(rest, fence_indent_));
            return;
        }
        close_leaf(); // A fence ends with the container it is in.
    } else if (leaf_ == Leaf::indented) {
        if (all && (blank(rest) || indent_of(rest).columns >= 4)) {
            code_.emplace_back(strip_indent(rest, 4));
            return;
        }
        close_leaf();
    }

    if (!all) {
        if (leaf_ == Leaf::paragraph && !blank(rest) && !starts_block(rest)) {
            lines_.emplace_back(trim_leading(rest));
            return;
        }
        close_containers(matched);
    }

    rest = open_containers(rest);

    if (blank(rest)) {
        if (leaf_ == Leaf::paragraph || leaf_ == Leaf::table) close_leaf();
        return;
    }
    const auto indent = indent_of(rest);
    if (indent.columns >= 4 && leaf_ != Leaf::paragraph) {
        begin_leaf(Leaf::indented);
        code_.emplace_back(strip_indent(rest, 4));
        return;
    }
    const auto text = rest.substr(indent.bytes);
    if (indent.columns < 4) {
        if (leaf_ == Leaf::paragraph) {
            if (const int level = setext_level(text)) {
                finish_paragraph(lines_.size(), level);
                lines_.clear();
                leaf_ = Leaf::none;
                return;
            }
        }
        if (thematic_break(text)) {
            begin_leaf(Leaf::none);
            emit(MarkdownBlock::Kind::rule);
            return;
        }
        std::string_view content;
        if (const int level = heading_level(text, content)) {
            begin_leaf(Leaf::none);
            auto& heading = emit(MarkdownBlock::Kind::heading);
            heading.level = level;
            heading.spans = inline_.parse(content);
            return;
        }
        if (const auto fence = fence_open(text)) {
            begin_leaf(Leaf::fenced);
            fence_ = *fence;
            fence_indent_ = indent.columns;
            return;
        }
        if (options_.gfm && leaf_ == Leaf::paragraph) {
            if (const auto align = delimiter_row(text)) {
                const auto header = split_row(lines_.back());
                if (header.size() == align->size()) {
                    // Lines before the header stay a paragraph of their own.
                    if (lines_.size() > 1) finish_paragraph(lines_.size() - 1);
                    const auto depth = leaf_depth_;
                    const auto quote = leaf_quote_;
                    lines_.clear();
                    leaf_ = Leaf::none;
                    target_.reset();
                    begin_leaf(Leaf::table);
                    leaf_depth_ = depth;
                    leaf_quote_ = quote;
                    table_.align = *align;
                    table_.align.resize(std::min(table_.align.size(), column_limit));
                    auto& cells = table_.rows.emplace_back();
                    for (std::size_t i = 0; i < table_.align.size(); ++i) cells.push_back(inline_.parse(header[i]));
                    return;
                }
            }
        }
    }
    if (leaf_ == Leaf::table) {
        if ((table_.rows.size() + 1) * table_.align.size() > table_cell_limit) {
            table_cut_ = true;
            return;
        }
        auto row = split_row(text);
        row.resize(table_.align.size());
        auto& cells = table_.rows.emplace_back();
        for (const auto& cell : row) cells.push_back(inline_.parse(cell));
        return;
    }
    if (leaf_ != Leaf::paragraph) begin_leaf(Leaf::paragraph);
    lines_.emplace_back(trim_leading(rest));
}

} // namespace

std::vector<MarkdownBlock> parse_markdown(std::string_view source, MarkdownOptions options) {
    return BlockParser(options).parse(source);
}

MarkdownInline inline_markdown(std::string_view source) {
    MarkdownInline spans;
    const auto append = [&spans](const MarkdownInline& run) {
        if (run.empty()) return;
        if (!spans.empty()) spans.push_back({" ", md_plain, {}});
        spans.insert(spans.end(), run.begin(), run.end());
    };
    for (const auto& block : parse_markdown(source, {.gfm = true, .breaks = true})) {
        switch (block.kind) {
        case MarkdownBlock::Kind::code:
            if (!block.code.empty()) append({{block.code, md_code, {}}});
            break;
        case MarkdownBlock::Kind::table:
            for (const auto& row : block.table.rows) {
                for (const auto& cell : row) append(cell);
            }
            break;
        case MarkdownBlock::Kind::rule: break;
        default: append(block.spans);
        }
    }
    return spans;
}

std::string plain_text(const MarkdownInline& spans) {
    std::string text;
    for (const auto& span : spans) text += span.text;
    return text;
}

} // namespace openui::wx::detail
