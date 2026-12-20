// Generated from upstream's parser (micromark with remark-gfm and remark-breaks for "gfm",
// plain micromark for "commonmark"). Each entry: name, mode, source, expected block dump.
{"paragraphs and breaks", true,
  "line one\n"
  "line two  \n"
  "hard\\\n"
  "escaped\n"
  "\n"
  "next paragraph",
  "d0 q0 p: line one⏎line two⏎hard⏎escaped\n"
  "d0 q0 p: next paragraph"},
{"commonmark soft breaks", false,
  "one\n"
  "two  \n"
  "three\n"
  "\n"
  "| a | b |\n"
  "|---|---|\n"
  "| 1 | 2 |\n"
  "\n"
  "~~kept~~ https://e.x",
  "d0 q0 p: one two⏎three\n"
  "d0 q0 p: | a | b | |---|---| | 1 | 2 |\n"
  "d0 q0 p: ~~kept~~ https://e.x"},
{"headings", true,
  "# One #\n"
  "## Two ##   \n"
  "###### Six\n"
  "####### seven\n"
  "#tag\n"
  "Setext\n"
  "===\n"
  "Second\n"
  "---\n"
  "# \n"
  "",
  "d0 q0 h1: One\n"
  "d0 q0 h2: Two\n"
  "d0 q0 h6: Six\n"
  "d0 q0 h1: ####### seven⏎#tag⏎Setext\n"
  "d0 q0 h2: Second\n"
  "d0 q0 h1: "},
{"emphasis", true,
  "**bold** *it* ***both*** __under__ _u_ snake_case_name\n"
  "*a **b** c* **a*b*c** *foo**bar*\n"
  "**unclosed *and* `code`\n"
  "~~gone~~ ~single~ ~~~three~~~",
  "d0 q0 p: [b:bold] [i:it] [bi:both] [b:under] [i:u] snake_case_name⏎[i:a ][bi:b][i: c] [b:a][bi:b][b:c] [i:foo**bar]⏎**unclosed [i:and] [c:code]⏎[s:gone] ~single~ ~~~three~~~"},
{"code spans", true,
  "`a` ``b`c`` ` d ` `unclosed\n"
  "`` ` `` ```x``",
  "d0 q0 p: [c:a] [c:b`c] [c:d] [c:unclosed `` ] [c: ```x]"},
{"links", true,
  "[Docs](https://example.invalid) [**bold** link](https://e.x/b \"title\") [wiki](https://w.example/Foo_(bar)) [a [b] c](https://e.x/n)\n"
  "<https://auto.example/x> see https://bare.example/path?q=1. and (https://p.example/a) done\n"
  "[angle](<https://e.x/c>) not[link] [x]( https://e.x/d )",
  "d0 q0 p: [@https://example.invalid:Docs] [b@https://e.x/b:bold][@https://e.x/b: link] [@https://w.example/Foo_(bar):wiki] [@https://e.x/n:a [b] c]⏎[@https://auto.example/x:https://auto.example/x] see [@https://bare.example/path?q=1:https://bare.example/path?q=1]. and ([@https://p.example/a:https://p.example/a]) done⏎[@https://e.x/c:angle] not[link] [@https://e.x/d:x]"},
{"bullets", true,
  "- one\n"
  "- two\n"
  "  - nested\n"
  "    - deeper\n"
  "      text\n"
  "- three\n"
  "+ plus starts a new list\n"
  "* star too",
  "d1 q0 item • \n"
  "d1 q0 p: one\n"
  "d1 q0 item • \n"
  "d1 q0 p: two\n"
  "d2 q0 item • \n"
  "d2 q0 p: nested\n"
  "d3 q0 item • \n"
  "d3 q0 p: deeper⏎text\n"
  "d1 q0 item • \n"
  "d1 q0 p: three\n"
  "d1 q0 item • \n"
  "d1 q0 p: plus starts a new list\n"
  "d1 q0 item • \n"
  "d1 q0 p: star too"},
{"ordered", true,
  "3. three\n"
  "4. four\n"
  "1. still four's list\n"
  "\n"
  "1) paren\n"
  "2) paren two\n"
  "\n"
  "7. seven\n"
  "\n"
  "para\n"
  "\n"
  "1. restart",
  "d1 q0 item 3. \n"
  "d1 q0 p: three\n"
  "d1 q0 item 4. \n"
  "d1 q0 p: four\n"
  "d1 q0 item 5. \n"
  "d1 q0 p: still four's list\n"
  "d1 q0 item 1. \n"
  "d1 q0 p: paren\n"
  "d1 q0 item 2. \n"
  "d1 q0 p: paren two\n"
  "d1 q0 item 7. \n"
  "d1 q0 p: seven\n"
  "d0 q0 p: para\n"
  "d1 q0 item 1. \n"
  "d1 q0 p: restart"},
{"loose items", true,
  "- first\n"
  "\n"
  "  second paragraph\n"
  "\n"
  "- next\n"
  "\n"
  "      indented code in item\n"
  "-\n"
  "  late text\n"
  "- ```js\n"
  "  let x = 1;\n"
  "  ```",
  "d1 q0 item • \n"
  "d1 q0 p: first\n"
  "d1 q0 p: second paragraph\n"
  "d1 q0 item • \n"
  "d1 q0 p: next\n"
  "d1 q0 code[]: \"indented code in item\"\n"
  "d1 q0 item • \n"
  "d1 q0 p: late text\n"
  "d1 q0 item • \n"
  "d1 q0 code[js]: \"let x = 1;\""},
{"tasks", true,
  "- [ ] open\n"
  "- [x] done\n"
  "- [X] upper\n"
  "- [ ]\n"
  "- [y] not a task\n"
  "1. [x] ordered task",
  "d1 q0 item • [ ] \n"
  "d1 q0 p: open\n"
  "d1 q0 item • [x] \n"
  "d1 q0 p: done\n"
  "d1 q0 item • [x] \n"
  "d1 q0 p: upper\n"
  "d1 q0 item • \n"
  "d1 q0 p: [ ]\n"
  "d1 q0 item • \n"
  "d1 q0 p: [y] not a task\n"
  "d1 q0 item 1. [x] \n"
  "d1 q0 p: ordered task"},
{"interrupts", true,
  "Steps:\n"
  "1. first\n"
  "2. second\n"
  "Text\n"
  "2. not a list\n"
  "More\n"
  "- bullet\n"
  "End\n"
  "-\n"
  "after",
  "d0 q0 p: Steps:\n"
  "d1 q0 item 1. \n"
  "d1 q0 p: first\n"
  "d1 q0 item 2. \n"
  "d1 q0 p: second⏎Text\n"
  "d1 q0 item 3. \n"
  "d1 q0 p: not a list⏎More\n"
  "d1 q0 item • \n"
  "d1 q0 p: bullet⏎End\n"
  "d1 q0 item • \n"
  "d0 q0 p: after"},
{"quotes", true,
  "> quoted *text*\n"
  "continued lazily\n"
  "\n"
  "> outer\n"
  ">> inner\n"
  "\n"
  "> - item in quote\n"
  "> - second\n"
  "\n"
  ">\n"
  "> after blank",
  "d0 q1 p: quoted [i:text]⏎continued lazily\n"
  "d0 q1 p: outer\n"
  "d0 q2 p: inner\n"
  "d1 q1 item • \n"
  "d1 q1 p: item in quote\n"
  "d1 q1 item • \n"
  "d1 q1 p: second\n"
  "d0 q1 p: after blank"},
{"rules", true,
  "***\n"
  "- - -\n"
  "___\n"
  "para\n"
  "***\n"
  "_ _ _ _",
  "d0 q0 hr\n"
  "d0 q0 hr\n"
  "d0 q0 hr\n"
  "d0 q0 p: para\n"
  "d0 q0 hr\n"
  "d0 q0 hr"},
{"fences", true,
  "```py extra {.x}\n"
  "x = 1\n"
  "  indented\n"
  "```\n"
  "~~~\n"
  "```not closing\n"
  "~~~~\n"
  "   ```\n"
  "   aligned\n"
  "    more\n"
  "   ```\n"
  "````\n"
  "``` inner\n"
  "````",
  "d0 q0 code[py]: \"x = 1\\n  indented\"\n"
  "d0 q0 code[]: \"```not closing\"\n"
  "d0 q0 code[]: \"aligned\\n more\"\n"
  "d0 q0 code[]: \"``` inner\""},
{"unclosed fence", true,
  "text\n"
  "```cpp\n"
  "**literal** <script>\n"
  "int x;",
  "d0 q0 p: text\n"
  "d0 q0 code[cpp]: \"**literal** <script>\\nint x;\""},
{"indented code", true,
  "    code line\n"
  "\n"
  "    after blank\n"
  "\n"
  "para\n"
  "    continued not code",
  "d0 q0 code[]: \"code line\\n\\nafter blank\"\n"
  "d0 q0 p: para⏎continued not code"},
{"tables", true,
  "Intro line\n"
  "| Name | Qty | Price |\n"
  "| :--- | :-: | ----: |\n"
  "| Apples | 3 | $1.20 |\n"
  "| **Pears** | 12 |\n"
  "| a | b | c | extra |\n"
  "no pipe row\n"
  "\n"
  "| one |\n"
  "|---|\n"
  "| x \\| y |\n"
  "\n"
  "| a | b |\n"
  "|---|\n"
  "mismatch stays text",
  "d0 q0 p: Intro line\n"
  "d0 q0 table [\"left\",\"center\",\"right\"]\n"
  "d0 q0   | Name | Qty | Price\n"
  "d0 q0   | Apples | 3 | $1.20\n"
  "d0 q0   | [b:Pears] | 12 | \n"
  "d0 q0   | a | b | c\n"
  "d0 q0   | no pipe row |  | \n"
  "d0 q0 table [null]\n"
  "d0 q0   | one\n"
  "d0 q0   | x | y\n"
  "d0 q0 p: | a | b |⏎|---|⏎mismatch stays text"},
{"table in item", true,
  "- list\n"
  "  | a | b |\n"
  "  |---|---|\n"
  "  | 1 | 2 |\n"
  "- next",
  "d1 q0 item • \n"
  "d1 q0 p: list\n"
  "d1 q0 table [null,null]\n"
  "d1 q0   | a | b\n"
  "d1 q0   | 1 | 2\n"
  "d1 q0 item • \n"
  "d1 q0 p: next"},
{"unicode", true,
  "# Café ☕\n"
  "**naïve** _résumé_ `日本`\n"
  "- 项目\n"
  "| 列 | 值 |\n"
  "|---|---|\n"
  "| 中 | ✓ |",
  "d0 q0 h1: Café ☕\n"
  "d0 q0 p: [b:naïve] [i:résumé] [c:日本]\n"
  "d1 q0 item • \n"
  "d1 q0 p: 项目⏎| 列 | 值 |⏎|---|---|⏎| 中 | ✓ |"},
{"streaming partial", true,
  "Some **bold\n"
  "- item\n"
  "| a | b |",
  "d0 q0 p: Some **bold\n"
  "d1 q0 item • \n"
  "d1 q0 p: item⏎| a | b |"},
