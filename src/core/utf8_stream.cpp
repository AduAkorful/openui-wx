#include "openui/wx/utf8_stream.hpp"

namespace openui::wx {

Utf8Stream::Utf8Stream(std::size_t byte_limit) : byte_limit_(byte_limit) {}

Utf8Stream::ByteResult Utf8Stream::Decoder::consume(unsigned char byte) noexcept {
    if (remaining != 0) {
        if (byte < minimum || byte > maximum) {
            return ByteResult::invalid;
        }
        minimum = 0x80;
        maximum = 0xbf;
        --remaining;
        return remaining == 0 ? ByteResult::complete : ByteResult::partial;
    }

    if (byte <= 0x7f) {
        return ByteResult::complete;
    }
    if (byte >= 0xc2 && byte <= 0xdf) {
        remaining = 1;
    } else if (byte >= 0xe0 && byte <= 0xef) {
        remaining = 2;
        // Exclude overlong encodings and surrogate code points.
        minimum = byte == 0xe0 ? 0xa0 : 0x80;
        maximum = byte == 0xed ? 0x9f : 0xbf;
    } else if (byte >= 0xf0 && byte <= 0xf4) {
        remaining = 3;
        minimum = byte == 0xf0 ? 0x90 : 0x80;
        maximum = byte == 0xf4 ? 0x8f : 0xbf;
    } else {
        return ByteResult::invalid;
    }

    return ByteResult::partial;
}

StreamStatus Utf8Stream::append(std::string_view bytes) {
    if (status_ != StreamStatus::open || bytes.empty()) {
        return status_;
    }
    if (bytes.size() > byte_limit_ - bytes_.size()) {
        return status_ = StreamStatus::byte_limit;
    }

    auto decoder = decoder_;
    auto complete_size = complete_size_;
    auto offset = bytes_.size();
    for (const char byte : bytes) {
        ++offset;
        const auto result = decoder.consume(static_cast<unsigned char>(byte));
        if (result == ByteResult::invalid) {
            return status_ = StreamStatus::invalid_utf8;
        }
        if (result == ByteResult::complete) {
            complete_size = offset;
        }
    }

    bytes_.append(bytes);
    decoder_ = decoder;
    complete_size_ = complete_size;
    return status_;
}

StreamStatus Utf8Stream::finish() noexcept {
    if (status_ == StreamStatus::open) {
        status_ = decoder_.remaining == 0 ? StreamStatus::finished : StreamStatus::truncated_utf8;
    }
    return status_;
}

StreamStatus Utf8Stream::cancel() noexcept {
    if (status_ == StreamStatus::open) {
        status_ = StreamStatus::cancelled;
    }
    return status_;
}

std::string_view Utf8Stream::source() const noexcept {
    return {bytes_.data(), complete_size_};
}

StreamStatus Utf8Stream::status() const noexcept {
    return status_;
}

} // namespace openui::wx
