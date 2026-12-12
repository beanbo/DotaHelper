#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dh {
// Commit the result only after clean EOF and the advertised byte count.
template <class Query, class Read>
bool ReadResponseBody(size_t limit, std::optional<size_t> expected, Query available, Read read,
                      std::vector<uint8_t>& output, std::string& error) {
    std::vector<uint8_t> bytes;
    for (;;) {
        unsigned long count = 0;
        if (!available(count)) {
            error = "Failed to query HTTP response";
            return false;
        }
        if (!count) break;
        if (count > limit - bytes.size()) {
            error = "HTTP size limit exceeded";
            return false;
        }
        size_t start = bytes.size();
        bytes.resize(start + count);
        unsigned long got = 0;
        if (!read(bytes.data() + start, count, got) || !got || got > count) {
            error = "Incomplete HTTP response";
            return false;
        }
        bytes.resize(start + got);
    }
    if (expected && bytes.size() != *expected) {
        error = "HTTP length mismatch";
        return false;
    }
    output.swap(bytes);
    return true;
}
}
