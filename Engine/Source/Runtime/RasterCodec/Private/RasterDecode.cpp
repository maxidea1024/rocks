#include "RasterDecodeInternal.h"

namespace rocks::raster {

namespace {

using Decoder = decltype(&detail::DecodePng);

Result<void> Decode(Decoder decoder, Allocator& allocator, Span<const uint8> bytes,
                    const DecodeLimits& limits, DecodeResult& out) noexcept {
    out.image.pixels.Clear();
    out.image.format = PixelFormat::Invalid;
    out.image.width = 0;
    out.image.height = 0;
    out.nonSrgbSource = false;
    out.failure = {};

    auto result = decoder(allocator, bytes, limits, out);
    if (!result) {
        out.image.pixels.Clear();
        out.image.format = PixelFormat::Invalid;
        out.image.width = 0;
        out.image.height = 0;
    }

    return result;
}

} // namespace

Result<void> DecodePng(Allocator& allocator, Span<const uint8> bytes, const DecodeLimits& limits,
                       DecodeResult& out) noexcept {
    return Decode(detail::DecodePng, allocator, bytes, limits, out);
}

Result<void> DecodeJpeg(Allocator& allocator, Span<const uint8> bytes, const DecodeLimits& limits,
                        DecodeResult& out) noexcept {
    return Decode(detail::DecodeJpeg, allocator, bytes, limits, out);
}

} // namespace rocks::raster
