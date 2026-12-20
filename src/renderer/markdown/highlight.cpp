#include "markdown/highlight.hpp"

#include <algorithm>
#include <span>
#include <string>

// A small lexer per language family, tuned so that each character takes the colour Prism's
// grammar (through react-syntax-highlighter, as upstream's CodeBlock uses it) gives it.
// tests/unit/highlight_test.cpp measures that agreement on samples coloured by Prism itself.

namespace openui::wx::detail {
namespace {

using Words = std::span<const std::string_view>;

bool word_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

bool word_char(char c) { return word_start(c) || (c >= '0' && c <= '9'); }

bool digit(char c) { return c >= '0' && c <= '9'; }

bool upper(char c) { return c >= 'A' && c <= 'Z'; }

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

char fold(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool same(std::string_view a, std::string_view b, bool folded) {
    if (!folded) return a == b;
    return a.size() == b.size()
        && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return fold(x) == fold(y); });
}

bool contains(Words words, std::string_view word, bool folded = false) {
    return std::any_of(words.begin(), words.end(), [&](std::string_view item) { return same(item, word, folded); });
}

enum class Family : unsigned char { none, clike, json, shell, css, markup, sql, yaml, diff };

// What distinguishes one C-like language's tokens from another's.
struct Grammar {
    Family family = Family::clike;
    Words keywords{}, control{}, booleans{}, builtins{}, classes{}, constants{};
    Words class_after{};    // a word after one of these is a class name
    Words function_after{}; // a word after one of these is a function name
    bool slash_comments = true;
    bool hash_comments = false;
    bool calls = true;            // a word before `(` is a function
    bool caps_constants = false;  // an all-capitals word is a constant
    bool capital_classes = false; // a capitalised word is a class name
    bool templates = false;       // backtick strings with `${}` interpolation
    char interpolation = 0;       // '$' for "${}" in double-quoted strings, '#' for "#{}"
    bool calls_first = false;     // a word before `(` is a function even after `class`
    bool regexes = false;         // `/.../flags` literals
    bool raw_backticks = false;   // backtick strings without interpolation
    bool triple_strings = false;  // """ and ''' strings, with f-string interpolation
    bool chars = false;           // 'x' is a character literal; otherwise ' delimits strings
    bool lifetimes = false;       // 'a is a lifetime
    bool macros = false;          // word! is a macro
    bool attributes = false;      // #[...] is an attribute
    bool annotations = false;     // @name is an annotation
    bool preprocessor = false;    // # directives
    bool dollar_variables = false;
    bool php_delimiters = false; // <?php and ?>
    bool colon_operator = true;  // `:` is an operator rather than punctuation
};

// Prism's word lists, by language. Where a list is long only the words likely in an answer's
// snippet are kept; a word missing here is drawn in the surrounding colour, as Prism draws
// any word it does not know.
constexpr std::string_view js_keywords[] = {
    "as",        "async",   "await",    "break", "case",   "catch",      "class",   "const",     "continue",
    "debugger",  "default", "delete",   "do",    "else",   "enum",       "export",  "extends",   "finally",
    "for",       "from",    "function", "get",   "if",     "implements", "import",  "in",        "instanceof",
    "interface", "let",     "new",      "null",  "of",     "package",    "private", "protected", "public",
    "return",    "set",     "static",   "super", "switch", "this",       "throw",   "try",       "typeof",
    "undefined", "var",     "void",     "while", "with",   "yield"};
constexpr std::string_view js_control[] = {"as",     "default",  "export", "from", "import",  "await", "break",
                                           "catch",  "continue", "do",     "else", "finally", "for",   "if",
                                           "return", "switch",   "throw",  "try",  "while",   "yield"};
constexpr std::string_view js_classes[] = {
    "Array", "ArrayBuffer", "BigInt", "Boolean", "DataView", "Date",        "Error",  "Function", "Intl",
    "JSON",  "Map",         "Math",   "Number",  "Object",   "Promise",     "Proxy",  "Reflect",  "RegExp",
    "Set",   "String",      "Symbol", "WeakMap", "WeakSet",  "WebAssembly", "console"};
constexpr std::string_view js_constants[] = {"document",    "localStorage",   "location", "navigator",
                                             "performance", "sessionStorage", "window"};
constexpr std::string_view ts_keywords[] = {
    "abstract",  "as",      "asserts",     "async",      "await",    "break",     "case",    "catch",
    "class",     "const",   "constructor", "continue",   "debugger", "declare",   "default", "delete",
    "do",        "else",    "enum",        "export",     "extends",  "finally",   "for",     "from",
    "function",  "get",     "if",          "implements", "import",   "in",        "infer",   "instanceof",
    "interface", "is",      "keyof",       "let",        "module",   "namespace", "new",     "null",
    "of",        "package", "private",     "protected",  "public",   "readonly",  "require", "return",
    "satisfies", "set",     "static",      "super",      "switch",   "this",      "throw",   "try",
    "type",      "typeof",  "undefined",   "var",        "void",     "while",     "with",    "yield"};
constexpr std::string_view ts_builtins[] = {"Array", "Function", "Promise", "any",    "boolean", "console",
                                            "never", "number",   "string",  "symbol", "unknown"};
constexpr std::string_view js_class_after[] = {"class", "extends", "implements", "instanceof", "interface", "new"};
constexpr std::string_view ts_class_after[] = {"class",     "extends", "implements", "instanceof",
                                               "interface", "new",     "type"};
constexpr std::string_view js_function_after[] = {"function"};
constexpr std::string_view true_false[] = {"false", "true"};

constexpr std::string_view python_keywords[] = {
    "and",    "as",   "assert", "async", "await",  "break",  "case",    "class",    "continue",
    "def",    "del",  "elif",   "else",  "except", "exec",   "finally", "for",      "from",
    "global", "if",   "import", "in",    "is",     "lambda", "match",   "nonlocal", "not",
    "or",     "pass", "print",  "raise", "return", "try",    "while",   "with",     "yield"};
constexpr std::string_view python_builtins[] = {
    "__import__", "abs",        "all",          "any",         "ascii",    "bin",     "bool",    "bytearray",
    "bytes",      "callable",   "chr",          "classmethod", "compile",  "complex", "delattr", "dict",
    "dir",        "divmod",     "enumerate",    "eval",        "filter",   "float",   "format",  "frozenset",
    "getattr",    "globals",    "hasattr",      "hash",        "help",     "hex",     "id",      "input",
    "int",        "isinstance", "issubclass",   "iter",        "len",      "list",    "locals",  "map",
    "max",        "memoryview", "min",          "next",        "object",   "oct",     "open",    "ord",
    "pow",        "property",   "range",        "repr",        "reversed", "round",   "set",     "setattr",
    "slice",      "sorted",     "staticmethod", "str",         "sum",      "super",   "tuple",   "type",
    "vars",       "zip"};
constexpr std::string_view python_booleans[] = {"False", "None", "True"};
constexpr std::string_view class_word[] = {"class"};
constexpr std::string_view def_word[] = {"def"};

constexpr std::string_view c_keywords[] = {
    "asm",    "auto",     "break",  "case",   "char",          "const",  "continue", "default",
    "do",     "double",   "else",   "enum",   "extern",        "float",  "for",      "goto",
    "if",     "inline",   "int",    "long",   "register",      "return", "short",    "signed",
    "sizeof", "static",   "struct", "switch", "typedef",       "typeof", "union",    "unsigned",
    "void",   "volatile", "while",  "_Bool",  "_Static_assert"};
constexpr std::string_view c_constants[] = {"EOF",    "NULL",     "stderr",   "stdin",
                                            "stdout", "__FILE__", "__LINE__", "__func__"};
constexpr std::string_view cpp_keywords[] = {"alignas",
                                             "alignof",
                                             "asm",
                                             "auto",
                                             "bool",
                                             "break",
                                             "case",
                                             "catch",
                                             "char",
                                             "char16_t",
                                             "char32_t",
                                             "char8_t",
                                             "class",
                                             "co_await",
                                             "co_return",
                                             "co_yield",
                                             "concept",
                                             "const",
                                             "const_cast",
                                             "consteval",
                                             "constexpr",
                                             "constinit",
                                             "continue",
                                             "decltype",
                                             "default",
                                             "delete",
                                             "do",
                                             "double",
                                             "dynamic_cast",
                                             "else",
                                             "enum",
                                             "explicit",
                                             "export",
                                             "extern",
                                             "final",
                                             "float",
                                             "for",
                                             "friend",
                                             "goto",
                                             "if",
                                             "import",
                                             "inline",
                                             "int",
                                             "int16_t",
                                             "int32_t",
                                             "int64_t",
                                             "int8_t",
                                             "long",
                                             "module",
                                             "mutable",
                                             "namespace",
                                             "new",
                                             "noexcept",
                                             "nullptr",
                                             "operator",
                                             "override",
                                             "private",
                                             "protected",
                                             "public",
                                             "register",
                                             "reinterpret_cast",
                                             "requires",
                                             "return",
                                             "short",
                                             "signed",
                                             "sizeof",
                                             "static",
                                             "static_assert",
                                             "static_cast",
                                             "struct",
                                             "switch",
                                             "template",
                                             "this",
                                             "thread_local",
                                             "throw",
                                             "try",
                                             "typedef",
                                             "typeid",
                                             "typename",
                                             "uint16_t",
                                             "uint32_t",
                                             "uint64_t",
                                             "uint8_t",
                                             "union",
                                             "unsigned",
                                             "using",
                                             "virtual",
                                             "void",
                                             "volatile",
                                             "wchar_t",
                                             "while"};
constexpr std::string_view cpp_class_after[] = {"class", "struct", "enum", "union", "typename", "concept"};
constexpr std::string_view c_class_after[] = {"struct", "enum", "union"};

constexpr std::string_view java_keywords[] = {
    "abstract", "assert",    "boolean",  "break",        "byte",     "case",   "catch",      "char",      "class",
    "const",    "continue",  "default",  "do",           "double",   "else",   "enum",       "exports",   "extends",
    "final",    "finally",   "float",    "for",          "goto",     "if",     "implements", "import",    "instanceof",
    "int",      "interface", "long",     "module",       "native",   "new",    "null",       "package",   "permits",
    "private",  "protected", "public",   "record",       "requires", "return", "sealed",     "short",     "static",
    "strictfp", "super",     "switch",   "synchronized", "this",     "throw",  "throws",     "transient", "try",
    "var",      "void",      "volatile", "while",        "yield"};
constexpr std::string_view java_class_after[] = {"class", "extends", "implements", "interface",
                                                 "new",   "enum",    "record",     "throws"};

constexpr std::string_view csharp_keywords[] = {
    "abstract",  "as",        "async",    "await",    "base",   "bool",     "break",     "byte",     "case",
    "catch",     "char",      "checked",  "class",    "const",  "continue", "decimal",   "default",  "delegate",
    "do",        "double",    "else",     "enum",     "event",  "explicit", "extern",    "finally",  "fixed",
    "float",     "for",       "foreach",  "get",      "goto",   "if",       "implicit",  "in",       "init",
    "int",       "interface", "internal", "is",       "lock",   "long",     "namespace", "new",      "null",
    "object",    "operator",  "out",      "override", "params", "private",  "protected", "public",   "readonly",
    "record",    "ref",       "return",   "sbyte",    "sealed", "set",      "short",     "sizeof",   "static",
    "string",    "struct",    "switch",   "this",     "throw",  "try",      "typeof",    "uint",     "ulong",
    "unchecked", "unsafe",    "ushort",   "using",    "var",    "virtual",  "void",      "volatile", "where",
    "while",     "yield"};
constexpr std::string_view csharp_class_after[] = {"class", "struct", "interface", "enum", "record", "new"};

constexpr std::string_view go_keywords[] = {"break",  "case",        "chan", "const",   "continue", "default", "defer",
                                            "else",   "fallthrough", "for",  "func",    "go",       "goto",    "if",
                                            "import", "interface",   "map",  "package", "range",    "return",  "select",
                                            "struct", "switch",      "type", "var"};
constexpr std::string_view go_booleans[] = {"_", "false", "iota", "nil", "true"};
constexpr std::string_view go_builtins[] = {
    "append", "bool",   "byte",    "cap",     "close",  "complex", "complex128", "complex64", "copy",
    "delete", "error",  "float32", "float64", "imag",   "int",     "int16",      "int32",     "int64",
    "int8",   "len",    "make",    "new",     "panic",  "print",   "println",    "real",      "recover",
    "rune",   "string", "uint",    "uint16",  "uint32", "uint64",  "uint8",      "uintptr"};

constexpr std::string_view rust_keywords[] = {
    "Self",  "abstract", "as",    "async",  "await",   "become", "box",     "break", "const", "continue",
    "crate", "do",       "dyn",   "else",   "enum",    "extern", "final",   "fn",    "for",   "if",
    "impl",  "in",       "let",   "loop",   "macro",   "match",  "mod",     "move",  "mut",   "override",
    "priv",  "pub",      "ref",   "return", "self",    "static", "struct",  "super", "trait", "try",
    "type",  "typeof",   "union", "unsafe", "unsized", "use",    "virtual", "where", "while", "yield",
    "bool",  "char",     "f32",   "f64",    "i8",      "i16",    "i32",     "i64",   "i128",  "isize",
    "str",   "u8",       "u16",   "u32",    "u64",     "u128",   "usize"};
constexpr std::string_view rust_class_after[] = {"struct", "enum", "trait", "type", "union", "impl"};
constexpr std::string_view rust_function_after[] = {"fn"};

constexpr std::string_view kotlin_keywords[] = {
    "abstract",  "actual",   "annotation",  "as",       "break",       "by",        "catch",  "class",
    "companion", "const",    "constructor", "continue", "crossinline", "data",      "do",     "dynamic",
    "else",      "enum",     "expect",      "external", "final",       "finally",   "for",    "fun",
    "get",       "if",       "import",      "in",       "infix",       "init",      "inline", "inner",
    "interface", "internal", "is",          "lateinit", "noinline",    "null",      "object", "open",
    "operator",  "out",      "override",    "package",  "private",     "protected", "public", "reified",
    "return",    "sealed",   "set",         "super",    "suspend",     "tailrec",   "this",   "throw",
    "to",        "try",      "typealias",   "val",      "var",         "vararg",    "when",   "where",
    "while"};
constexpr std::string_view kotlin_function_after[] = {"fun"};

constexpr std::string_view swift_keywords[] = {
    "Any",      "Self",      "actor",    "as",       "associatedtype", "async",     "await",       "break",
    "case",     "catch",     "class",    "continue", "convenience",    "default",   "defer",       "deinit",
    "didSet",   "do",        "dynamic",  "else",     "enum",           "extension", "fallthrough", "fileprivate",
    "final",    "for",       "func",     "get",      "guard",          "if",        "import",      "in",
    "indirect", "infix",     "init",     "inout",    "internal",       "is",        "lazy",        "let",
    "mutating", "open",      "operator", "optional", "override",       "private",   "protocol",    "public",
    "repeat",   "required",  "rethrows", "return",   "self",           "set",       "some",        "static",
    "struct",   "subscript", "super",    "switch",   "throw",          "throws",    "try",         "typealias",
    "var",      "weak",      "where",    "while",    "willSet"};
constexpr std::string_view swift_booleans[] = {"false", "nil", "true"};
constexpr std::string_view swift_function_after[] = {"func"};

constexpr std::string_view php_keywords[] = {
    "abstract",   "and",       "array",     "as",      "break",     "callable", "case",       "catch",   "class",
    "clone",      "const",     "continue",  "declare", "default",   "die",      "do",         "echo",    "else",
    "elseif",     "empty",     "enum",      "eval",    "exit",      "extends",  "final",      "finally", "fn",
    "for",        "foreach",   "function",  "global",  "goto",      "if",       "implements", "include", "include_once",
    "instanceof", "insteadof", "interface", "isset",   "list",      "match",    "namespace",  "never",   "new",
    "or",         "parent",    "print",     "private", "protected", "public",   "readonly",   "require", "require_once",
    "return",     "self",      "static",    "switch",  "throw",     "trait",    "try",        "unset",   "use",
    "var",        "while",     "xor",       "yield",   "null",      "bool",     "float",      "int",     "iterable",
    "mixed",      "object",    "string",    "void"};

constexpr std::string_view ruby_keywords[] = {
    "BEGIN",     "END",     "alias",  "and",    "begin",   "break",  "case",   "class",  "def",     "define_method",
    "defined",   "do",      "each",   "else",   "elsif",   "end",    "ensure", "extend", "for",     "if",
    "in",        "include", "module", "new",    "next",    "nil",    "not",    "or",     "prepend", "private",
    "protected", "public",  "raise",  "redo",   "require", "rescue", "retry",  "return", "self",    "super",
    "then",      "throw",   "undef",  "unless", "until",   "when",   "while",  "yield"};
constexpr std::string_view ruby_class_after[] = {"class", "module"};

constexpr Grammar javascript_grammar{.keywords = js_keywords,
                                     .control = js_control,
                                     .booleans = true_false,
                                     .classes = js_classes,
                                     .constants = js_constants,
                                     .class_after = js_class_after,
                                     .function_after = js_function_after,
                                     .caps_constants = true,
                                     .capital_classes = true,
                                     .templates = true,
                                     .regexes = true};
constexpr Grammar typescript_grammar{.keywords = ts_keywords,
                                     .booleans = true_false,
                                     .builtins = ts_builtins,
                                     .class_after = ts_class_after,
                                     .function_after = js_function_after,
                                     .caps_constants = true,
                                     .templates = true,
                                     .regexes = true,
                                     .annotations = true};
constexpr Grammar python_grammar{.keywords = python_keywords,
                                 .booleans = python_booleans,
                                 .builtins = python_builtins,
                                 .class_after = class_word,
                                 .function_after = def_word,
                                 .slash_comments = false,
                                 .hash_comments = true,
                                 .calls = false,
                                 .triple_strings = true,
                                 .annotations = true,
                                 .colon_operator = false};
constexpr Grammar c_grammar{.keywords = c_keywords,
                            .booleans = true_false,
                            .constants = c_constants,
                            .class_after = c_class_after,
                            .chars = true,
                            .preprocessor = true};
constexpr Grammar cpp_grammar{.keywords = cpp_keywords,
                              .booleans = true_false,
                              .constants = c_constants,
                              .class_after = cpp_class_after,
                              .chars = true,
                              .preprocessor = true};
constexpr Grammar java_grammar{.keywords = java_keywords,
                               .booleans = true_false,
                               .class_after = java_class_after,
                               .caps_constants = true,
                               .capital_classes = true,
                               .chars = true,
                               .annotations = true};
constexpr Grammar csharp_grammar{.keywords = csharp_keywords,
                                 .booleans = true_false,
                                 .class_after = csharp_class_after,
                                 .chars = true,
                                 .annotations = false,
                                 .preprocessor = true};
constexpr Grammar go_grammar{
    .keywords = go_keywords, .booleans = go_booleans, .builtins = go_builtins, .raw_backticks = true, .chars = true};
constexpr Grammar rust_grammar{.keywords = rust_keywords,
                               .booleans = true_false,
                               .class_after = rust_class_after,
                               .function_after = rust_function_after,
                               .caps_constants = true,
                               .capital_classes = true,
                               .chars = true,
                               .lifetimes = true,
                               .macros = true,
                               .attributes = true};
constexpr Grammar kotlin_grammar{.keywords = kotlin_keywords,
                                 .booleans = true_false,
                                 .class_after = class_word,
                                 .function_after = kotlin_function_after,
                                 .interpolation = '$',
                                 .calls_first = true,
                                 .chars = true,
                                 .annotations = true};
constexpr Grammar swift_grammar{.keywords = swift_keywords,
                                .booleans = swift_booleans,
                                .class_after = class_word,
                                .function_after = swift_function_after,
                                .capital_classes = true,
                                .annotations = true};
constexpr Grammar php_grammar{.keywords = php_keywords,
                              .booleans = true_false,
                              .class_after = class_word,
                              .hash_comments = true,
                              .dollar_variables = true,
                              .php_delimiters = true};
constexpr Grammar ruby_grammar{.keywords = ruby_keywords,
                               .booleans = true_false,
                               .class_after = ruby_class_after,
                               .function_after = def_word,
                               .slash_comments = false,
                               .hash_comments = true,
                               .calls = false,
                               .interpolation = '#'};

constexpr Grammar json_grammar{.family = Family::json};
constexpr Grammar shell_grammar{.family = Family::shell};
constexpr Grammar css_grammar{.family = Family::css};
constexpr Grammar markup_grammar{.family = Family::markup};
constexpr Grammar sql_grammar{.family = Family::sql};
constexpr Grammar yaml_grammar{.family = Family::yaml};
constexpr Grammar diff_grammar{.family = Family::diff};

struct Language {
    std::string_view names; // Prism's name and aliases, space separated
    const Grammar* grammar;
};

constexpr Language languages[] = {
    {"javascript js jsx", &javascript_grammar},
    {"typescript ts tsx", &typescript_grammar},
    {"python py", &python_grammar},
    {"json webmanifest json5 jsonp", &json_grammar},
    {"bash sh shell zsh", &shell_grammar},
    {"css scss less", &css_grammar},
    {"markup html xml svg mathml ssml atom rss", &markup_grammar},
    {"c", &c_grammar},
    {"cpp c++ objectivec objc", &cpp_grammar},
    {"csharp cs dotnet", &csharp_grammar},
    {"java", &java_grammar},
    {"go golang", &go_grammar},
    {"rust rs", &rust_grammar},
    {"kotlin kt kts", &kotlin_grammar},
    {"swift", &swift_grammar},
    {"php", &php_grammar},
    {"ruby rb", &ruby_grammar},
    {"sql", &sql_grammar},
    {"yaml yml", &yaml_grammar},
    {"diff patch", &diff_grammar},
};

const Grammar* find_grammar(std::string_view language) {
    std::string name;
    for (const char c : language) name += fold(c);
    if (name.empty()) return nullptr;
    for (const auto& entry : languages) {
        for (std::size_t start = 0; start < entry.names.size();) {
            const auto end = std::min(entry.names.find(' ', start), entry.names.size());
            if (entry.names.substr(start, end - start) == name) return entry.grammar;
            start = end + 1;
        }
    }
    return nullptr;
}

class Lexer {
public:
    explicit Lexer(std::string_view code) : code_(code) {}

    std::vector<CodeRun> take() && {
        if (runs_.empty() || runs_.back().start + runs_.back().length < code_.size())
            emit(runs_.empty() ? 0 : runs_.back().start + runs_.back().length, code_.size(), CodeToken::plain);
        return std::move(runs_);
    }

    void clike(const Grammar& grammar, std::size_t begin, std::size_t end, CodeToken base, char closing = 0);
    void json(std::size_t begin, std::size_t end);
    void shell(std::size_t begin, std::size_t end);
    void css(std::size_t begin, std::size_t end, CodeToken base = CodeToken::plain);
    void markup(std::size_t begin, std::size_t end);
    void sql(std::size_t begin, std::size_t end);
    void yaml(std::size_t begin, std::size_t end);
    void diff(std::size_t begin, std::size_t end);

    std::size_t last_end() const { return end_; }

private:
    void emit(std::size_t start, std::size_t end, CodeToken token) {
        if (end <= start) return;
        if (!runs_.empty() && runs_.back().token == token && runs_.back().start + runs_.back().length == start)
            runs_.back().length += end - start;
        else
            runs_.push_back({start, end - start, token});
    }

    char at(std::size_t i) const { return i < code_.size() ? code_[i] : '\0'; }
    std::size_t line_end(std::size_t i, std::size_t end) const { return std::min(code_.find('\n', i), end); }
    std::size_t word_end(std::size_t i, std::size_t end) const {
        while (i < end && word_char(code_[i])) ++i;
        return i;
    }
    // The end of a CSS name, which may hold dashes.
    std::size_t css_name_end(std::size_t i, std::size_t end) const {
        while (i < end && (word_char(code_[i]) || code_[i] == '-')) ++i;
        return i;
    }
    std::size_t skip_blank(std::size_t i, std::size_t end) const {
        while (i < end && (blank(code_[i]) || code_[i] == '\n')) ++i;
        return i;
    }
    // Just past the next `c` at or after i, or `end` when none comes before it.
    std::size_t past(char c, std::size_t i, std::size_t end) const {
        const auto found = code_.find(c, i);
        return found == std::string_view::npos || found >= end ? end : found + 1;
    }
    std::size_t quoted_end(std::size_t i, std::size_t end, char quote, bool multiline) const;
    std::size_t number_end(std::size_t i, std::size_t end) const;
    void string(const Grammar& grammar, std::size_t start, std::size_t close, char quote, std::size_t body);

    std::string_view code_;
    std::vector<CodeRun> runs_;
    std::size_t end_ = 0;
};

// The end of a string opened by `quote` at i, past the closing quote or at the line's end.
std::size_t Lexer::quoted_end(std::size_t i, std::size_t end, char quote, bool multiline) const {
    for (++i; i < end; ++i) {
        if (code_[i] == '\\')
            ++i;
        else if (code_[i] == quote)
            return i + 1;
        else if (code_[i] == '\n' && !multiline)
            return i;
    }
    return std::min(i, end);
}

std::size_t Lexer::number_end(std::size_t i, std::size_t end) const {
    const auto start = i;
    while (i < end) {
        const char c = code_[i];
        if (word_char(c)
            || (c == '.' && at(i + 1) != '.' && i > start
                && !(i + 1 < end && word_start(code_[i + 1]) && !digit(code_[i - 1]))))
            ++i;
        else if (c == '.' && i == start)
            ++i;
        else if ((c == '+' || c == '-') && (fold(code_[i - 1]) == 'e') && !(fold(code_[start + 1]) == 'x'))
            ++i;
        else
            break;
    }
    return i;
}

// A string from `start` to `close`, its body from `body`: interpolations in JavaScript
// templates and Python f-strings are lexed as code.
void Lexer::string(const Grammar& grammar, std::size_t start, std::size_t close, char quote, std::size_t body) {
    // How an interpolation opens, and how its braces are drawn: Python's f-strings use a bare
    // brace, Ruby `#{`, JavaScript templates and Kotlin `${`.
    std::string_view opener;
    CodeToken mark = CodeToken::interpolation_mark;
    if (grammar.templates && quote == '`')
        opener = "${";
    else if (grammar.interpolation == '$' && quote == '"')
        opener = "${";
    else if (grammar.interpolation == '#' && quote == '"') {
        opener = "#{";
        mark = CodeToken::punctuation;
    } else if (grammar.triple_strings && body > start && fold(code_[body - 1]) != fold(quote)
               && code_.substr(start, body - start).find_first_of("fF") != std::string_view::npos) {
        opener = "{";
        mark = CodeToken::punctuation;
    }
    if (opener.empty()) {
        emit(start, close, CodeToken::string);
        return;
    }
    auto i = body;
    emit(start, body, CodeToken::string);
    while (i < close) {
        const auto open = code_.find(opener, i);
        if (open == std::string_view::npos || open >= close) break;
        if (opener == "{" && at(open + 1) == '{') { // {{ is a literal brace
            emit(i, open + 2, CodeToken::string);
            i = open + 2;
            continue;
        }
        emit(i, open, CodeToken::string);
        const auto inner = open + opener.size();
        emit(open, inner, mark);
        clike(grammar, inner, close, CodeToken::interpolation, '}');
        i = end_;
        if (i < close && code_[i] == '}') {
            emit(i, i + 1, mark);
            ++i;
        }
    }
    emit(i, close, CodeToken::string);
}

void Lexer::clike(const Grammar& g, std::size_t begin, std::size_t end, CodeToken base, char closing) {
    std::string_view previous_word; // the last word, when nothing but space followed it
    bool value_before = false;      // whether the last token ends an operand, so `/` divides
    int depth = 0;
    auto i = begin;
    while (i < end) {
        const char c = code_[i];
        const auto rest = code_.substr(i, end - i);
        if (closing && c == closing && depth == 0) break;
        if (blank(c) || c == '\n') {
            const auto next = skip_blank(i, end);
            emit(i, next, base);
            i = next;
            continue;
        }
        const bool line_start = i == 0 || code_.substr(0, i).find_last_not_of(" \t") == std::string_view::npos
            || code_[code_.substr(0, i).find_last_not_of(" \t")] == '\n';
        std::string_view word_before = previous_word;
        previous_word = {};
        if ((g.slash_comments && rest.starts_with("//")) || (g.hash_comments && c == '#' && !rest.starts_with("#["))) {
            const auto next = line_end(i, end);
            emit(i, next, CodeToken::comment);
            i = next;
            continue;
        }
        if (g.slash_comments && rest.starts_with("/*")) {
            const auto close = code_.find("*/", i + 2);
            const auto next = close == std::string_view::npos || close + 2 > end ? end : close + 2;
            emit(i, next, CodeToken::comment);
            i = next;
            continue;
        }
        if (g.preprocessor && c == '#' && line_start) {
            const auto name = skip_blank(i + 1, end);
            const auto name_end = word_end(name, end);
            const auto line = line_end(i, end);
            emit(i, name, CodeToken::property);
            emit(name, name_end, CodeToken::keyword);
            auto j = name_end;
            while (j < line) {
                if (code_[j] == '"' || (code_[j] == '<' && code_.substr(name, name_end - name) == "include")) {
                    const auto close = code_[j] == '<' ? past('>', j, line) : quoted_end(j, line, '"', false);
                    emit(j, close, CodeToken::string);
                    j = close;
                } else {
                    emit(j, j + 1, CodeToken::property);
                    ++j;
                }
            }
            i = line;
            continue;
        }
        if (g.attributes && rest.starts_with("#[")) {
            int nest = 0;
            auto j = i + 1;
            for (; j < end; ++j) {
                if (code_[j] == '[')
                    ++nest;
                else if (code_[j] == ']' && --nest == 0)
                    break;
            }
            const auto next = std::min(j + 1, end);
            emit(i, next, CodeToken::attr_name);
            i = next;
            continue;
        }
        if (g.annotations && c == '@' && word_start(at(i + 1))) {
            auto j = word_end(i + 1, end);
            while (at(j) == '.' && word_start(at(j + 1))) j = word_end(j + 1, end);
            emit(i, j, CodeToken::punctuation);
            i = j;
            value_before = false;
            continue;
        }
        if (g.triple_strings && (rest.starts_with("\"\"\"") || rest.starts_with("'''"))) {
            const auto close = code_.find(rest.substr(0, 3), i + 3);
            const auto next = close == std::string_view::npos || close + 3 > end ? end : close + 3;
            emit(i, next, CodeToken::string);
            i = next;
            value_before = true;
            continue;
        }
        // A string prefix (Python's f, r, b; C's L, u8) runs into its quote.
        std::size_t quote_at = i;
        if (word_start(c)) {
            auto j = i;
            while (j < end && j - i < 3 && (word_start(code_[j]) || digit(code_[j]))) ++j;
            const bool prefix = j < end && (code_[j] == '"' || (code_[j] == '\'' && !g.chars))
                && code_.substr(i, j - i).find_first_not_of("fFrRbBuUL8") == std::string_view::npos;
            if (prefix) quote_at = j;
        }
        const char quote = at(quote_at);
        if (quote_at < end && (quote == '"' || quote == '\'' || (quote == '`' && (g.templates || g.raw_backticks)))
            && !(quote == '\'' && g.lifetimes && word_start(at(quote_at + 1)) && at(quote_at + 2) != '\'')) {
            if (g.triple_strings && code_.substr(quote_at, 3) == std::string(3, quote)) {
                const auto close = code_.find(code_.substr(quote_at, 3), quote_at + 3);
                const auto next = close == std::string_view::npos || close + 3 > end ? end : close + 3;
                string(g, i, next, quote, quote_at + 3);
                i = next;
            } else {
                const auto next = quote == '`' && g.raw_backticks ? past('`', quote_at + 1, end)
                                                                  : quoted_end(quote_at, end, quote, quote == '`');
                string(g, i, next, quote, quote_at + 1);
                i = next;
            }
            value_before = true;
            continue;
        }
        if (c == '\'' && g.lifetimes) {
            const auto next = word_end(i + 1, end);
            emit(i, next, CodeToken::symbol);
            i = next;
            continue;
        }
        if (g.regexes && c == '/' && !value_before && at(i + 1) != '/' && at(i + 1) != '*') {
            auto j = i + 1;
            bool in_class = false;
            for (; j < end && code_[j] != '\n'; ++j) {
                if (code_[j] == '\\')
                    ++j;
                else if (code_[j] == '[')
                    in_class = true;
                else if (code_[j] == ']')
                    in_class = false;
                else if (code_[j] == '/' && !in_class)
                    break;
            }
            if (j < end && code_[j] == '/') {
                const auto next = word_end(j + 1, end);
                emit(i, next, CodeToken::regex);
                i = next;
                value_before = true;
                continue;
            }
        }
        if (g.php_delimiters && (rest.starts_with("<?php") || rest.starts_with("?>"))) {
            const auto next = i + (c == '<' ? 5 : 2);
            emit(i, next, CodeToken::important);
            i = next;
            continue;
        }
        if (g.dollar_variables && c == '$' && word_start(at(i + 1))) {
            const auto next = word_end(i + 1, end);
            emit(i, next, CodeToken::variable);
            i = next;
            value_before = true;
            continue;
        }
        if (digit(c) || (c == '.' && digit(at(i + 1)))) {
            const auto next = number_end(i, end);
            emit(i, next, CodeToken::number);
            i = next;
            value_before = true;
            continue;
        }
        if (word_start(c) || (c == '$' && g.regexes) || (c == '#' && g.regexes && word_start(at(i + 1)))) {
            const auto next = word_end(i + 1, end);
            const auto word = code_.substr(i, next - i);
            const auto after = skip_blank(next, end);
            CodeToken token = base;
            if (g.calls_first && at(after) == '(')
                token = CodeToken::function;
            else if (!word_before.empty() && contains(g.class_after, word_before))
                token = CodeToken::class_name;
            else if (!word_before.empty() && contains(g.function_after, word_before))
                token = CodeToken::function;
            else if (contains(g.booleans, word))
                token = CodeToken::boolean;
            else if (contains(g.control, word))
                token = CodeToken::control;
            else if (contains(g.keywords, word))
                token = CodeToken::keyword;
            else if (contains(g.builtins, word))
                token = CodeToken::builtin;
            else if (g.macros && at(next) == '!' && at(next + 1) != '=')
                token = CodeToken::property;
            else if (g.calls && at(after) == '(')
                token = CodeToken::function;
            else if (contains(g.classes, word))
                token = CodeToken::class_name;
            else if (contains(g.constants, word))
                token = CodeToken::constant;
            else if (g.caps_constants && upper(word.front()) && word.size() > 1
                     && word.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string_view::npos)
                token = CodeToken::constant;
            else if (g.capital_classes && upper(word.front()) && word.size() > 1)
                token = CodeToken::class_name;
            const auto stop = token == CodeToken::property && g.macros ? next + 1 : next;
            emit(i, stop, token);
            previous_word = word;
            value_before = token != CodeToken::keyword && token != CodeToken::control;
            i = stop;
            continue;
        }
        // Operators and punctuation, one run each.
        const bool punctuation = std::string_view("{}[]();,.").find(c) != std::string_view::npos
            || (c == ':' && !g.colon_operator && at(i + 1) != '=');
        if (c == '{' || c == '(' || c == '[') ++depth;
        if (c == '}' || c == ')' || c == ']') --depth;
        if (punctuation) {
            const bool scope = c == ':' && at(i + 1) == ':';
            emit(i, i + (scope ? 2 : 1), CodeToken::punctuation);
            i += scope ? 2 : 1;
            value_before = c == ')' || c == ']' || c == '}';
            continue;
        }
        if (std::string_view("+-*/%=&|^!~<>?:").find(c) != std::string_view::npos) {
            auto j = i + 1;
            while (j < end && std::string_view("+-*/%=&|^!~<>?:").find(code_[j]) != std::string_view::npos
                   && !(code_[j] == '/' && (at(j + 1) == '/' || at(j + 1) == '*')))
                ++j;
            emit(i, j, CodeToken::operator_);
            i = j;
            value_before = false;
            continue;
        }
        emit(i, i + 1, base);
        ++i;
        value_before = false;
    }
    end_ = i;
}

void Lexer::json(std::size_t begin, std::size_t end) {
    auto i = begin;
    while (i < end) {
        const char c = code_[i];
        const auto rest = code_.substr(i, end - i);
        if (rest.starts_with("//")) {
            const auto next = line_end(i, end);
            emit(i, next, CodeToken::comment);
            i = next;
        } else if (rest.starts_with("/*")) {
            const auto close = code_.find("*/", i + 2);
            const auto next = close == std::string_view::npos || close + 2 > end ? end : close + 2;
            emit(i, next, CodeToken::comment);
            i = next;
        } else if (c == '"' || c == '\'') {
            const auto next = quoted_end(i, end, c, false);
            emit(i, next, at(skip_blank(next, end)) == ':' ? CodeToken::property : CodeToken::string);
            i = next;
        } else if (digit(c) || (c == '-' && digit(at(i + 1)))) {
            const auto next = number_end(i + 1, end);
            emit(i, next, CodeToken::number);
            i = next;
        } else if (word_start(c)) {
            const auto next = word_end(i, end);
            const auto word = code_.substr(i, next - i);
            emit(i, next,
                 word == "true" || word == "false" ? CodeToken::boolean
                     : word == "null"              ? CodeToken::keyword
                                                   : CodeToken::plain);
            i = next;
        } else {
            emit(i, i + 1,
                 c == ':'                                                          ? CodeToken::operator_
                     : std::string_view("{}[],").find(c) != std::string_view::npos ? CodeToken::punctuation
                                                                                   : CodeToken::plain);
            ++i;
        }
    }
}

constexpr std::string_view shell_keywords[] = {"if",   "then", "else",     "elif",   "fi", "for",  "while", "in",
                                               "case", "esac", "function", "select", "do", "done", "until"};
constexpr std::string_view shell_builtins[] = {
    ".",      ":",       "alias",  "bind", "break", "builtin",   "caller",   "cd",     "command", "continue", "declare",
    "echo",   "enable",  "eval",   "exec", "exit",  "export",    "getopts",  "hash",   "help",    "let",      "local",
    "logout", "mapfile", "printf", "pwd",  "read",  "readarray", "readonly", "return", "set",     "shift",    "shopt",
    "source", "test",    "times",  "trap", "type",  "typeset",   "ulimit",   "umask",  "unalias", "unset"};
constexpr std::string_view shell_commands[] = {
    "apt",   "apt-get", "awk",     "basename", "bash",   "brew",  "bzip2", "cargo",    "cat",    "chmod", "chown",
    "cmake", "cp",      "curl",    "cut",      "date",   "df",    "diff",  "dirname",  "docker", "du",    "env",
    "file",  "find",    "git",     "grep",     "gunzip", "gzip",  "head",  "hostname", "kill",   "less",  "ln",
    "ls",    "make",    "man",     "mkdir",    "mv",     "nano",  "node",  "npm",      "npx",    "ping",  "pip",
    "ps",    "python",  "python3", "rm",       "rmdir",  "rsync", "scp",   "sed",      "sh",     "sleep", "sort",
    "ssh",   "sudo",    "tail",    "tar",      "tee",    "top",   "touch", "tr",       "uname",  "uniq",  "unzip",
    "vim",   "wc",      "wget",    "which",    "whoami", "xargs", "yarn",  "zip"};
constexpr std::string_view shell_environment[] = {
    "BASH", "BASHOPTS", "BASH_VERSION", "COLUMNS", "EDITOR", "EUID",   "HOME", "HOSTNAME", "HOSTTYPE",
    "IFS",  "LANG",     "LINES",        "LOGNAME", "OLDPWD", "OSTYPE", "PATH", "PPID",     "PS1",
    "PWD",  "RANDOM",   "SHELL",        "SHLVL",   "TERM",   "UID",    "USER"};

void Lexer::shell(std::size_t begin, std::size_t end) {
    // Prism's shell words count only where a command could stand: after space or `;|&(`.
    const auto separated = [&](std::size_t i) {
        return i == begin || std::string_view(" \t\n;|&(").find(code_[i - 1]) != std::string_view::npos;
    };
    const auto terminated = [&](std::size_t i) {
        return i >= end || std::string_view(" \t\n;|&)").find(code_[i]) != std::string_view::npos;
    };
    std::string_view previous;
    auto i = begin;
    const auto variable = [&](std::size_t j, std::size_t stop) {
        // $name, ${...}, $( and the special parameters.
        if (at(j + 1) == '{') {
            const auto close = past('}', j, stop);
            emit(j, close, CodeToken::variable);
            return close;
        }
        if (at(j + 1) == '(') {
            emit(j, j + 2, CodeToken::variable);
            return j + 2;
        }
        auto next = word_end(j + 1, stop);
        if (next == j + 1 && j + 1 < stop
            && std::string_view("#?$!@*-0123456789").find(code_[j + 1]) != std::string_view::npos)
            next = j + 2;
        const auto name = code_.substr(j + 1, next - j - 1);
        emit(j, next, contains(shell_environment, name) ? CodeToken::constant : CodeToken::variable);
        return next;
    };
    while (i < end) {
        const char c = code_[i];
        if (c == '#' && i == begin && at(i + 1) == '!') {
            const auto next = line_end(i, end);
            emit(i, next, CodeToken::important);
            i = next;
        } else if (c == '#' && separated(i)) {
            const auto next = line_end(i, end);
            emit(i, next, CodeToken::comment);
            i = next;
        } else if (c == '\'') {
            const auto close = code_.find('\'', i + 1);
            const auto next = close == std::string_view::npos || close >= end ? end : close + 1;
            emit(i, next, CodeToken::string);
            i = next;
        } else if (c == '"') {
            const auto close = quoted_end(i, end, '"', true);
            auto j = i;
            while (j < close) {
                const auto dollar = code_.find('$', j);
                if (dollar == std::string_view::npos || dollar + 1 >= close
                    || !(word_start(code_[dollar + 1]) || code_[dollar + 1] == '{')) {
                    emit(j, close, CodeToken::string);
                    break;
                }
                emit(j, dollar, CodeToken::string);
                j = variable(dollar, close - 1);
            }
            i = close;
        } else if (c == '$') {
            i = variable(i, end);
        } else if (c == '-' && separated(i) && (word_char(at(i + 1)) || (at(i + 1) == '-' && word_char(at(i + 2))))) {
            auto next = i + 1;
            while (next < end && (word_char(code_[next]) || code_[next] == '-' || code_[next] == '.')) ++next;
            emit(i, next, CodeToken::variable);
            i = next;
        } else if (word_start(c) || digit(c) || c == '.') {
            auto next = i;
            while (next < end
                   && (word_char(code_[next]) || code_[next] == '-' || code_[next] == '.' || code_[next] == '/'))
                ++next;
            const auto word = code_.substr(i, next - i);
            CodeToken token = CodeToken::plain;
            const bool command = separated(i) && terminated(next);
            if (separated(i) && at(next) == '=' && word.find_first_of("-/") == std::string_view::npos)
                token = contains(shell_environment, word) ? CodeToken::constant : CodeToken::variable;
            else if (separated(i) && (previous == "for" || previous == "select")
                     && word.find_first_of("-/.") == std::string_view::npos)
                token = CodeToken::variable;
            else if (command && contains(shell_keywords, word))
                token = CodeToken::keyword;
            else if (command && contains(shell_builtins, word))
                token = CodeToken::class_name;
            else if (command && contains(shell_commands, word))
                token = CodeToken::function;
            else if (command && (word == "true" || word == "false"))
                token = CodeToken::boolean;
            else if (separated(i) && word.find_first_not_of("0123456789.,") == std::string_view::npos
                     && digit(word.front()))
                token = CodeToken::number;
            emit(i, next, token);
            previous = word;
            i = next;
        } else {
            CodeToken token = CodeToken::plain;
            auto next = i + 1;
            if (std::string_view("|&<>=!").find(c) != std::string_view::npos) {
                while (next < end && std::string_view("|&<>=~").find(code_[next]) != std::string_view::npos) ++next;
                token = CodeToken::operator_;
            } else if (std::string_view("{}[];()\\").find(c) != std::string_view::npos) {
                token = CodeToken::punctuation;
            }
            emit(i, next, token);
            if (!blank(c)) previous = {};
            i = next;
        }
    }
}

void Lexer::css(std::size_t begin, std::size_t end, CodeToken base) {
    auto i = begin;
    bool value = false; // inside a declaration's value, after its colon
    // The declarations and nested rules inside `{}` differ from the selectors outside.
    const auto value_token = [&](std::size_t j, std::size_t stop) {
        const char c = code_[j];
        if (digit(c) || ((c == '.' || c == '-') && digit(at(j + 1)))) {
            auto next = j + 1;
            while (next < stop && (digit(code_[next]) || code_[next] == '.')) ++next;
            emit(j, next, CodeToken::number);
            auto unit = next;
            while (unit < stop && (word_char(code_[unit]) || code_[unit] == '%')) ++unit;
            emit(next, unit, CodeToken::unit);
            return unit;
        }
        if (c == '#' && word_char(at(j + 1))) {
            const auto next = word_end(j + 1, stop);
            emit(j, next, base);
            return next;
        }
        if (c == '!' && word_start(at(j + 1))) {
            const auto next = word_end(j + 1, stop);
            emit(j, next, CodeToken::important);
            return next;
        }
        if (std::string_view("+*/").find(c) != std::string_view::npos || (c == '-' && blank(at(j + 1)))) {
            emit(j, j + 1, CodeToken::operator_);
            return j + 1;
        }
        if (word_start(c) || c == '-') {
            auto next = j + 1;
            while (next < stop && (word_char(code_[next]) || code_[next] == '-')) ++next;
            const auto word = code_.substr(j, next - j);
            emit(j, next,
                 at(next) == '('                                                        ? CodeToken::function
                     : word == "and" || word == "not" || word == "only" || word == "or" ? CodeToken::keyword
                     : word.starts_with("--")                                           ? CodeToken::variable
                                                                                        : base);
            return next;
        }
        if (c == '"' || c == '\'') {
            const auto next = quoted_end(j, stop, c, false);
            emit(j, next, CodeToken::string);
            return next;
        }
        emit(j, j + 1, std::string_view("{}();:,").find(c) != std::string_view::npos ? CodeToken::punctuation : base);
        return j + 1;
    };
    while (i < end) {
        const char c = code_[i];
        if (code_.substr(i, 2) == "/*") {
            const auto close = code_.find("*/", i + 2);
            const auto next = close == std::string_view::npos || close + 2 > end ? end : close + 2;
            emit(i, next, CodeToken::comment);
            i = next;
            continue;
        }
        if (blank(c) || c == '\n') {
            emit(i, i + 1, base);
            ++i;
            continue;
        }
        if (value) {
            if (c == ';' || c == '}') value = false;
            i = value_token(i, end);
            continue;
        }
        if (c == '@') {
            // An at-rule: its keyword, then a prelude lexed like a value up to `{` or `;`.
            const auto name = word_end(i + 1, end);
            auto stop = i;
            while (stop < end && code_[stop] != '{' && code_[stop] != ';') ++stop;
            emit(i, name, CodeToken::atrule);
            for (auto j = name; j < stop;) {
                if (blank(code_[j]) || code_[j] == '\n') {
                    emit(j, j + 1, CodeToken::atrule);
                    ++j;
                } else if (const auto name_end = css_name_end(j, stop); word_start(code_[j]) && at(name_end) == ':') {
                    emit(j, name_end, CodeToken::property);
                    j = name_end;
                } else {
                    const auto saved = base;
                    base = CodeToken::atrule;
                    j = value_token(j, stop);
                    base = saved;
                }
            }
            i = stop;
            continue;
        }
        if (c == '{' || c == '}' || c == ';') {
            emit(i, i + 1, CodeToken::punctuation);
            ++i;
            continue;
        }
        // A selector runs to the next `{`; a declaration's property to its colon.
        auto stop = i;
        while (stop < end && std::string_view("{};").find(code_[stop]) == std::string_view::npos) ++stop;
        if (stop < end && code_[stop] == '{') {
            auto last = stop;
            while (last > i && (blank(code_[last - 1]) || code_[last - 1] == '\n')) --last;
            emit(i, last, CodeToken::selector);
            emit(last, stop, base);
            i = stop;
            continue;
        }
        const auto colon = code_.find(':', i);
        if (colon != std::string_view::npos && colon < stop) {
            auto last = colon;
            while (last > i && blank(code_[last - 1])) --last;
            emit(i, last, CodeToken::property);
            emit(last, colon, base);
            emit(colon, colon + 1, CodeToken::punctuation);
            i = colon + 1;
            value = true;
            continue;
        }
        i = value_token(i, end);
    }
}

void Lexer::markup(std::size_t begin, std::size_t end) {
    auto i = begin;
    while (i < end) {
        const auto rest = code_.substr(i, end - i);
        if (rest.starts_with("<!--")) {
            const auto close = code_.find("-->", i + 4);
            const auto next = close == std::string_view::npos || close + 3 > end ? end : close + 3;
            emit(i, next, CodeToken::comment);
            i = next;
            continue;
        }
        if (rest.front() == '&') {
            auto j = i + 1;
            if (at(j) == '#') ++j;
            while (j < end && word_char(code_[j])) ++j;
            if (j > i + 1 && at(j) == ';') {
                emit(i, j + 1, CodeToken::entity);
                i = j + 1;
                continue;
            }
        }
        if (rest.front() == '<'
            && (word_start(at(i + 1)) || at(i + 1) == '/' || at(i + 1) == '!' || at(i + 1) == '?')) {
            const bool closing = at(i + 1) == '/';
            if (at(i + 1) == '!' || at(i + 1) == '?') { // a doctype or declaration
                const auto close = past('>', i, end);
                const bool shut = code_[close - 1] == '>' && close > i + 2;
                emit(i, i + 2, CodeToken::punctuation);
                emit(i + 2, shut ? close - 1 : close, CodeToken::plain);
                if (shut) emit(close - 1, close, CodeToken::punctuation);
                i = close;
                continue;
            }
            const auto name = i + (closing ? 2 : 1);
            auto j = name;
            while (j < end && (word_char(code_[j]) || code_[j] == '-' || code_[j] == ':' || code_[j] == '.')) ++j;
            const auto tag = code_.substr(name, j - name);
            emit(i, name, CodeToken::punctuation);
            emit(name, j, CodeToken::tag);
            while (j < end && code_[j] != '>') {
                const char c = code_[j];
                if (blank(c) || c == '\n') {
                    emit(j, j + 1, CodeToken::tag);
                    ++j;
                } else if (c == '/' && at(j + 1) == '>') {
                    break;
                } else if (c == '=') {
                    emit(j, j + 1, CodeToken::punctuation);
                    ++j;
                    if (at(j) == '"' || at(j) == '\'') {
                        const char quote = code_[j];
                        const auto close = code_.find(quote, j + 1);
                        const auto stop = close == std::string_view::npos || close >= end ? end : close;
                        emit(j, j + 1, CodeToken::punctuation);
                        emit(j + 1, stop, CodeToken::attr_value);
                        if (stop < end) emit(stop, stop + 1, CodeToken::punctuation);
                        j = std::min(stop + 1, end);
                    } else {
                        auto stop = j;
                        while (stop < end && !blank(code_[stop]) && code_[stop] != '\n' && code_[stop] != '>') ++stop;
                        emit(j, stop, CodeToken::attr_value);
                        j = stop;
                    }
                } else {
                    auto stop = j;
                    while (stop < end && !blank(code_[stop])
                           && std::string_view("\n=>/").find(code_[stop]) == std::string_view::npos)
                        ++stop;
                    if (stop == j) ++stop;
                    emit(j, stop, CodeToken::attr_name);
                    j = stop;
                }
            }
            const auto close = std::min(j + (at(j) == '/' ? 2 : 1), end);
            emit(j, close, CodeToken::punctuation);
            i = close;
            // A script or style element's content is that language's code.
            if (!closing && (tag == "script" || tag == "style")) {
                const auto finish = std::min(code_.find("</" + std::string(tag), i), end);
                if (tag == "script")
                    clike(javascript_grammar, i, finish, CodeToken::plain);
                else
                    css(i, finish);
                i = finish;
            }
            continue;
        }
        auto next = i + 1;
        while (next < end && code_[next] != '<' && code_[next] != '&') ++next;
        emit(i, next, CodeToken::plain);
        i = next;
    }
}

constexpr std::string_view sql_keywords[] = {
    "ADD",       "ALL",         "ALTER",     "ANALYZE",    "ANY",        "AS",      "ASC",          "AUTO_INCREMENT",
    "BEGIN",     "BIGINT",      "BINARY",    "BIT",        "BLOB",       "BOOL",    "BOOLEAN",      "BY",
    "CALL",      "CASCADE",     "CASE",      "CHAR",       "CHARACTER",  "CHECK",   "COLLATE",      "COLUMN",
    "COLUMNS",   "COMMENT",     "COMMIT",    "CONSTRAINT", "CREATE",     "CROSS",   "CURRENT_DATE", "CURRENT_TIMESTAMP",
    "CURSOR",    "DATABASE",    "DATE",      "DATETIME",   "DECIMAL",    "DECLARE", "DEFAULT",      "DELETE",
    "DESC",      "DESCRIBE",    "DISTINCT",  "DO",         "DOUBLE",     "DROP",    "ELSE",         "END",
    "ENUM",      "ESCAPE",      "EXCEPT",    "EXEC",       "EXECUTE",    "EXISTS",  "EXPLAIN",      "FETCH",
    "FIRST",     "FLOAT",       "FOR",       "FOREIGN",    "FROM",       "FULL",    "FUNCTION",     "GRANT",
    "GROUP",     "HAVING",      "IF",        "INDEX",      "INNER",      "INSERT",  "INT",          "INTEGER",
    "INTERSECT", "INTERVAL",    "INTO",      "JOIN",       "KEY",        "LEFT",    "LIMIT",        "LOCK",
    "MERGE",     "NATURAL",     "NO",        "OFFSET",     "ON",         "OPEN",    "ORDER",        "OUTER",
    "OVER",      "PARTITION",   "PRIMARY",   "PROCEDURE",  "REFERENCES", "REPLACE", "RETURN",       "RETURNS",
    "REVOKE",    "RIGHT",       "ROLLBACK",  "ROW",        "ROWS",       "SCHEMA",  "SELECT",       "SET",
    "SMALLINT",  "TABLE",       "TEMPORARY", "TEXT",       "THEN",       "TIME",    "TIMESTAMP",    "TO",
    "TOP",       "TRANSACTION", "TRIGGER",   "TRUNCATE",   "UNION",      "UNIQUE",  "UNSIGNED",     "UPDATE",
    "USE",       "USING",       "VALUES",    "VARCHAR",    "VIEW",       "WHEN",    "WHERE",        "WHILE",
    "WINDOW",    "WITH"};
constexpr std::string_view sql_functions[] = {"AVG", "COUNT", "FIRST", "FORMAT", "LAST",  "LCASE", "LEN",  "MAX",
                                              "MID", "MIN",   "MOD",   "NOW",    "ROUND", "SUM",   "UCASE"};
constexpr std::string_view sql_operators[] = {"AND",  "BETWEEN", "DIV", "ILIKE",  "IN",    "IS",
                                              "LIKE", "NOT",     "OR",  "REGEXP", "RLIKE", "XOR"};
constexpr std::string_view sql_booleans[] = {"FALSE", "NULL", "TRUE"};

void Lexer::sql(std::size_t begin, std::size_t end) {
    auto i = begin;
    while (i < end) {
        const char c = code_[i];
        const auto rest = code_.substr(i, end - i);
        if (rest.starts_with("--") || c == '#') {
            const auto next = line_end(i, end);
            emit(i, next, CodeToken::comment);
            i = next;
        } else if (rest.starts_with("/*")) {
            const auto close = code_.find("*/", i + 2);
            const auto next = close == std::string_view::npos || close + 2 > end ? end : close + 2;
            emit(i, next, CodeToken::comment);
            i = next;
        } else if (c == '\'' || c == '"') {
            const auto next = quoted_end(i, end, c, true);
            emit(i, next, CodeToken::string);
            i = next;
        } else if (c == '`') {
            const auto next = past('`', i + 1, end);
            emit(i, next, CodeToken::plain);
            i = next;
        } else if (c == '@' && word_start(at(i + 1))) {
            const auto next = word_end(i + 1, end);
            emit(i, next, CodeToken::variable);
            i = next;
        } else if (digit(c)) {
            const auto next = number_end(i, end);
            emit(i, next, CodeToken::number);
            i = next;
        } else if (word_start(c)) {
            const auto next = word_end(i, end);
            const auto word = code_.substr(i, next - i);
            emit(i, next,
                 contains(sql_functions, word, true) && at(skip_blank(next, end)) == '(' ? CodeToken::function
                     : contains(sql_booleans, word, true)                                ? CodeToken::boolean
                     : contains(sql_operators, word, true)                               ? CodeToken::operator_
                     : contains(sql_keywords, word, true)                                ? CodeToken::keyword
                                                                                         : CodeToken::plain);
            i = next;
        } else {
            emit(i, i + 1,
                 std::string_view("+-*/=%^~&|!<>").find(c) != std::string_view::npos ? CodeToken::operator_
                     : std::string_view(";[]().,").find(c) != std::string_view::npos ? CodeToken::punctuation
                                                                                     : CodeToken::plain);
            ++i;
        }
    }
}

void Lexer::yaml(std::size_t begin, std::size_t end) {
    for (auto line = begin; line < end;) {
        const auto stop = line_end(line, end);
        auto i = line;
        // Indentation and sequence dashes, then perhaps a key.
        while (i < stop) {
            if (blank(code_[i])) {
                emit(i, i + 1, CodeToken::plain);
                ++i;
            } else if (code_[i] == '-' && (i + 1 == stop || blank(code_[i + 1]))) {
                emit(i, i + 1, CodeToken::punctuation);
                ++i;
            } else {
                break;
            }
        }
        if (code_.substr(i, 3) == "---" || code_.substr(i, 3) == "...") {
            emit(i, stop, CodeToken::punctuation);
            line = stop + 1;
            emit(stop, std::min(line, end), CodeToken::plain);
            continue;
        }
        // A comment starts at '#' after space; strings may hold one.
        auto comment = stop;
        for (auto j = i; j < stop; ++j) {
            if (code_[j] == '"' || code_[j] == '\'')
                j = quoted_end(j, stop, code_[j], false) - 1;
            else if (code_[j] == '#' && (j == line || blank(code_[j - 1]))) {
                comment = j;
                break;
            }
        }
        auto colon = std::string_view::npos;
        for (auto j = i; j < comment; ++j) {
            if (code_[j] == '"' || code_[j] == '\'')
                j = quoted_end(j, comment, code_[j], false) - 1;
            else if (code_[j] == ':' && (j + 1 == comment || blank(code_[j + 1]))) {
                colon = j;
                break;
            }
        }
        if (colon != std::string_view::npos) {
            emit(i, colon, CodeToken::atrule);
            emit(colon, colon + 1, CodeToken::punctuation);
            i = colon + 1;
        }
        // The value: a scalar alone is a number, boolean or null if it reads as one.
        auto first = i;
        while (first < comment && blank(code_[first])) ++first;
        auto last = comment;
        while (last > first && blank(code_[last - 1])) --last;
        emit(i, first, CodeToken::plain);
        const auto scalar = code_.substr(first, last - first);
        const auto lower = [&] {
            std::string out;
            for (const char c : scalar) out += fold(c);
            return out;
        }();
        CodeToken token = CodeToken::plain;
        if (!scalar.empty() && (scalar.front() == '"' || scalar.front() == '\''))
            token = CodeToken::string;
        else if (lower == "true" || lower == "false")
            token = CodeToken::important; // Prism's "boolean important"
        else if (lower == "null" || lower == "~")
            token = CodeToken::important;
        else if (!scalar.empty() && (scalar.front() == '&' || scalar.front() == '*'))
            token = CodeToken::important;
        else if (!scalar.empty() && scalar.starts_with("!"))
            token = CodeToken::tag;
        else if (!scalar.empty() && scalar.find_first_not_of("0123456789.+-_eE") == std::string_view::npos
                 && scalar.find_first_of("0123456789") != std::string_view::npos)
            token = CodeToken::number;
        if (!scalar.empty() && std::string_view("[{").find(scalar.front()) != std::string_view::npos) {
            for (auto j = first; j < last; ++j)
                emit(j, j + 1,
                     std::string_view("[]{},").find(code_[j]) != std::string_view::npos ? CodeToken::punctuation
                                                                                        : CodeToken::plain);
        } else {
            emit(first, last, token);
        }
        emit(last, comment, CodeToken::plain);
        emit(comment, stop, CodeToken::comment);
        line = stop + 1;
        emit(stop, std::min(line, end), CodeToken::plain);
    }
}

void Lexer::diff(std::size_t begin, std::size_t end) {
    for (auto line = begin; line < end;) {
        const auto stop = std::min(line_end(line, end) + 1, end);
        const auto text = code_.substr(line, stop - line);
        CodeToken token = CodeToken::plain;
        if (text.starts_with("+++") || text.starts_with("---") || text.starts_with("***") || text.starts_with("@@"))
            token = CodeToken::plain;
        else if (text.starts_with('+') || text.starts_with('>'))
            token = CodeToken::inserted;
        else if (text.starts_with('-') || text.starts_with('<'))
            token = CodeToken::deleted;
        emit(line, stop, token);
        line = stop;
    }
}

constexpr std::uint32_t inherit = CodeTheme::inherit;

constexpr CodeTheme make_dark() {
    CodeTheme theme;
    theme.background = 0x1e1e1e;
    theme.text = 0xd4d4d4;
    theme.script = 0x9cdcfe;
    theme.style = 0xce9178;
    auto& t = theme.tokens;
    const auto set = [&t](CodeToken token, std::uint32_t colour) { t[static_cast<std::size_t>(token)] = colour; };
    set(CodeToken::plain, inherit);
    set(CodeToken::comment, 0x6a9955);
    set(CodeToken::string, 0xce9178);
    set(CodeToken::number, 0xb5cea8);
    set(CodeToken::keyword, 0x569cd6);
    set(CodeToken::control, 0xc586c0);
    set(CodeToken::function, 0xdcdcaa);
    set(CodeToken::class_name, 0x4ec9b0);
    set(CodeToken::property, 0x9cdcfe);
    set(CodeToken::variable, 0x9cdcfe);
    set(CodeToken::constant, 0x9cdcfe);
    set(CodeToken::builtin, 0xce9178);
    set(CodeToken::boolean, 0x569cd6);
    set(CodeToken::operator_, 0xd4d4d4);
    set(CodeToken::punctuation, 0xd4d4d4);
    set(CodeToken::tag, 0x569cd6);
    set(CodeToken::attr_name, 0x9cdcfe);
    set(CodeToken::attr_value, 0xce9178);
    set(CodeToken::selector, 0xd7ba7d);
    set(CodeToken::atrule, 0xce9178);
    set(CodeToken::important, 0x569cd6);
    set(CodeToken::entity, 0x569cd6);
    set(CodeToken::regex, 0xd16969);
    set(CodeToken::inserted, 0xb5cea8);
    set(CodeToken::deleted, 0xce9178);
    set(CodeToken::symbol, 0xb5cea8);
    set(CodeToken::unit, 0xb5cea8);
    set(CodeToken::interpolation, 0x9cdcfe);
    set(CodeToken::interpolation_mark, 0x569cd6);
    return theme;
}

constexpr CodeTheme make_light() {
    CodeTheme theme;
    theme.background = 0xfafafa;
    theme.text = theme.script = theme.style = 0x383a42;
    auto& t = theme.tokens;
    const auto set = [&t](CodeToken token, std::uint32_t colour) { t[static_cast<std::size_t>(token)] = colour; };
    constexpr std::uint32_t text = 0x383a42, grey = 0xa0a1a7, green = 0x50a14f, amber = 0xb76b01, purple = 0xa626a4,
                            red = 0xe45649, blue = 0x4078f2;
    set(CodeToken::plain, inherit);
    set(CodeToken::comment, grey);
    for (const auto token : {CodeToken::string, CodeToken::builtin, CodeToken::inserted, CodeToken::regex,
                             CodeToken::attr_value, CodeToken::selector})
        set(token, green);
    for (const auto token : {CodeToken::number, CodeToken::boolean, CodeToken::constant, CodeToken::class_name,
                             CodeToken::attr_name, CodeToken::atrule})
        set(token, amber);
    set(CodeToken::keyword, purple);
    set(CodeToken::control, purple);
    for (const auto token :
         {CodeToken::property, CodeToken::tag, CodeToken::deleted, CodeToken::important, CodeToken::symbol})
        set(token, red);
    for (const auto token : {CodeToken::variable, CodeToken::operator_, CodeToken::function}) set(token, blue);
    set(CodeToken::punctuation, text);
    set(CodeToken::entity, text);
    set(CodeToken::interpolation_mark, text);
    set(CodeToken::unit, inherit);
    set(CodeToken::interpolation, inherit);
    theme.italic = 1u << static_cast<unsigned>(CodeToken::comment);
    return theme;
}

constexpr CodeTheme dark_theme = make_dark();
constexpr CodeTheme light_theme = make_light();

} // namespace

bool known_language(std::string_view language) { return find_grammar(language) != nullptr; }

std::vector<CodeRun> highlight_code(std::string_view code, std::string_view language) {
    Lexer lexer(code);
    if (const auto* grammar = find_grammar(language)) {
        switch (grammar->family) {
        case Family::clike: lexer.clike(*grammar, 0, code.size(), CodeToken::plain); break;
        case Family::json: lexer.json(0, code.size()); break;
        case Family::shell: lexer.shell(0, code.size()); break;
        case Family::css: lexer.css(0, code.size()); break;
        case Family::markup: lexer.markup(0, code.size()); break;
        case Family::sql: lexer.sql(0, code.size()); break;
        case Family::yaml: lexer.yaml(0, code.size()); break;
        case Family::diff: lexer.diff(0, code.size()); break;
        case Family::none: break;
        }
    }
    return std::move(lexer).take();
}

const CodeTheme& code_theme_dark() { return dark_theme; }
const CodeTheme& code_theme_light() { return light_theme; }

std::uint32_t code_colour(const CodeTheme& theme, CodeToken token, std::string_view language) {
    const auto colour = theme.tokens[static_cast<std::size_t>(token)];
    if (colour != CodeTheme::inherit) return colour;
    // Upstream styles the code element by its exact language class, so only these names
    // (not their aliases) take the script or style colour.
    if (language == "javascript" || language == "jsx" || language == "typescript" || language == "tsx")
        return theme.script;
    if (language == "css") return theme.style;
    return theme.text;
}

} // namespace openui::wx::detail
