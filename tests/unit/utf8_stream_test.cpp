#include "openui/wx/utf8_stream.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

using openui::wx::StreamStatus;
using openui::wx::Utf8Stream;

namespace {

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void every_two_chunk_partition() {
    const std::string_view source = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x8c\x8d!";
    for (std::size_t split = 0; split <= source.size(); ++split) {
        Utf8Stream stream(source.size());
        check(stream.append(source.substr(0, split)) == StreamStatus::open, "valid prefix rejected");
        auto complete = split;
        while (complete < source.size()
            && (static_cast<unsigned char>(source[complete]) & 0xc0) == 0x80) {
            --complete;
        }
        check(stream.source() == source.substr(0, complete), "incomplete scalar was exposed");
        check(stream.append(source.substr(split)) == StreamStatus::open, "valid continuation rejected");
        check(stream.finish() == StreamStatus::finished, "complete stream did not finish");
        check(stream.source() == source, "partition changed the accepted source");
        check(stream.append("later") == StreamStatus::finished, "finished stream reopened");
    }
}

void single_byte_chunks() {
    const std::string_view source = "\xf4\x8f\xbf\xbf";
    Utf8Stream stream;
    for (const char& byte : source) {
        check(stream.append({&byte, 1}) == StreamStatus::open, "valid byte rejected");
    }
    check(stream.source() == source && stream.finish() == StreamStatus::finished,
          "single-byte chunks changed the maximum Unicode scalar");
}

void invalid_sequences_are_atomic() {
    for (const auto invalid : {"\x80", "\xc0\x80", "\xe0\x9f\x80", "\xed\xa0\x80",
                               "\xf0\x8f\xbf\xbf", "\xf4\x90\x80\x80", "\xf5", "\xe2x"}) {
        Utf8Stream stream;
        stream.append("accepted");
        check(stream.append(invalid) == StreamStatus::invalid_utf8, "invalid sequence accepted");
        check(stream.source() == "accepted", "invalid append changed the accepted source");
        check(stream.finish() == StreamStatus::invalid_utf8, "terminal error was lost");
    }

    Utf8Stream stream;
    stream.append("accepted\xe2");
    check(stream.append("\x82\xac\x80") == StreamStatus::invalid_utf8, "invalid tail accepted");
    check(stream.source() == "accepted", "part of a rejected chunk became visible");
}

void terminal_conditions() {
    Utf8Stream truncated;
    truncated.append("a\xf0\x90");
    check(truncated.finish() == StreamStatus::truncated_utf8, "truncated input accepted");
    check(truncated.source() == "a", "truncated scalar became visible");

    Utf8Stream bounded(3);
    bounded.append("a\xe2\x82");
    check(bounded.append("\xac") == StreamStatus::byte_limit, "hidden bytes escaped the limit");
    check(bounded.source() == "a", "exceeding the limit changed the accepted source");

    Utf8Stream cancelled;
    cancelled.append("first");
    check(cancelled.cancel() == StreamStatus::cancelled, "stream did not cancel");
    check(cancelled.append("later") == StreamStatus::cancelled, "cancelled stream accepted bytes");
    check(cancelled.source() == "first", "cancel discarded the accepted source");

    Utf8Stream empty(0);
    check(empty.append({}) == StreamStatus::open, "empty chunk exceeded the limit");
    check(empty.finish() == StreamStatus::finished && empty.source().empty(), "empty stream changed");
}

} // namespace

int main() {
    every_two_chunk_partition();
    single_byte_chunks();
    invalid_sequences_are_atomic();
    terminal_conditions();
}
