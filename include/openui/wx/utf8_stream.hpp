#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace openui::wx {

enum class StreamStatus {
    open,
    finished,
    cancelled,
    byte_limit,
    invalid_utf8,
    truncated_utf8,
};

// One bounded source stream. A failed append preserves the preceding accepted
// source. After a terminal status, subsequent calls return that same status.
class Utf8Stream {
public:
    explicit Utf8Stream(std::size_t byte_limit = 1024 * 1024);
    Utf8Stream(const Utf8Stream&) = delete;
    Utf8Stream& operator=(const Utf8Stream&) = delete;

    StreamStatus append(std::string_view bytes);
    StreamStatus finish() noexcept;
    StreamStatus cancel() noexcept;

    // Valid until the next nonempty append. A partial trailing code point is hidden.
    [[nodiscard]] std::string_view source() const noexcept;
    [[nodiscard]] StreamStatus status() const noexcept;

private:
    enum class ByteResult { complete, partial, invalid };

    struct Decoder {
        ByteResult consume(unsigned char byte) noexcept;

        unsigned char remaining = 0;
        unsigned char minimum = 0x80;
        unsigned char maximum = 0xbf;
    };

    std::size_t byte_limit_;
    std::string bytes_;
    std::size_t complete_size_ = 0;
    Decoder decoder_;
    StreamStatus status_ = StreamStatus::open;
};

} // namespace openui::wx
