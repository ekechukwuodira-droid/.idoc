// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/compression.hpp"

#include <zstd.h>
#include <limits>
#include <stdexcept>
#include <string>

namespace idoc::compression {

std::vector<uint8_t> compress(const std::vector<uint8_t>& data, int level) {
    const size_t bound = ZSTD_compressBound(data.size());
    if (bound == 0) {
        throw std::runtime_error("zstd compress failed: invalid input size");
    }

    std::vector<uint8_t> out(bound);
    size_t written = ZSTD_compress(out.data(), out.size(),
                                    data.data(), data.size(), level);
    if (ZSTD_isError(written)) {
        throw std::runtime_error(std::string("zstd compress failed: ") +
                                  ZSTD_getErrorName(written));
    }
    out.resize(written);
    return out;
}

std::vector<uint8_t> decompress(const std::vector<uint8_t>& compressed) {
    const unsigned long long content_size =
        ZSTD_getFrameContentSize(compressed.data(), compressed.size());

    if (content_size == ZSTD_CONTENTSIZE_ERROR) {
        throw std::runtime_error("zstd decompress failed: not a valid zstd frame");
    }
    if (content_size == ZSTD_CONTENTSIZE_UNKNOWN) {
        throw std::runtime_error("zstd decompress failed: frame content size unknown "
                                 "(streaming frames are not supported)");
    }
    if (content_size > static_cast<unsigned long long>(
                           std::numeric_limits<size_t>::max())) {
        throw std::runtime_error("zstd decompress failed: frame is too large for this platform");
    }

    std::vector<uint8_t> out(static_cast<size_t>(content_size));
    // ZSTD_decompress permits a zero-sized destination for an empty frame.
    size_t written = ZSTD_decompress(out.data(), out.size(),
                                      compressed.data(), compressed.size());
    if (ZSTD_isError(written)) {
        throw std::runtime_error(std::string("zstd decompress failed: ") +
                                  ZSTD_getErrorName(written));
    }
    if (written != out.size()) {
        throw std::runtime_error("zstd decompress failed: frame content size changed during decode");
    }
    return out;
}

} // namespace idoc::compression
