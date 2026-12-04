#pragma once

#include <Base/Endian.h>
#include <Base/NumericLimits.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::raster::detail {

inline Result<void> Fail(DecodeResult& out, Diagnostic code, ErrorCode error,
                         uint64 offset) noexcept {
    out.failure = {code, error, offset};
    return Result<void>::Failure(error);
}

inline Result<void> Invalid(DecodeResult& out, uint64 offset) noexcept {
    return Fail(out, Diagnostic::InvalidSource, ErrorCode::CorruptData, offset);
}

inline Result<void> Unsupported(DecodeResult& out, uint64 offset) noexcept {
    return Fail(out, Diagnostic::UnsupportedSourceFormat, ErrorCode::Unsupported, offset);
}

inline Result<void> Resource(DecodeResult& out, ErrorCode error) noexcept {
    return Fail(out, Diagnostic::None, error, 0);
}

inline Result<void> OverLimit(DecodeResult& out, uint64 offset) noexcept {
    return Fail(out, Diagnostic::InvalidSource, ErrorCode::CapacityExceeded, offset);
}

constexpr uint32 PixelBytes(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::G8:
        return 1;
    case PixelFormat::GA8:
    case PixelFormat::G16:
        return 2;
    case PixelFormat::RGBA8:
    case PixelFormat::GA16:
        return 4;
    case PixelFormat::RGBA16:
        return 8;
    default:
        return 0;
    }
}

inline Result<void> AllocateImage(const DecodeLimits& limits, PixelFormat format, uint32 width,
                                  uint32 height, DecodeResult& out) noexcept {
    if (width == 0 || height == 0 || PixelBytes(format) == 0) {
        return Invalid(out, 0);
    }

    if (width > limits.maxDimension || height > limits.maxDimension || limits.maxSlices == 0) {
        return Fail(out, Diagnostic::InvalidSource, ErrorCode::CapacityExceeded, 0);
    }

    const uint64 cap = limits.maxPixelBytes < NumericLimits<usize>::Max()
                           ? limits.maxPixelBytes
                           : static_cast<uint64>(NumericLimits<usize>::Max());
    const uint64 rowBytes = uint64{width} * PixelBytes(format);
    if (rowBytes > cap / height) {
        return Fail(out, Diagnostic::InvalidSource, ErrorCode::CapacityExceeded, 0);
    }

    out.image.format = format;
    out.image.width = width;
    out.image.height = height;
    auto resized = out.image.pixels.TryAppendUninitialized(static_cast<usize>(rowBytes * height));
    if (!resized) {
        return Resource(out, resized.Error());
    }

    return Result<void>::Success();
}

constexpr uint8 ExpandToByte(uint32 value, uint32 bits) noexcept {
    const uint32 maximum = bits >= 32 ? NumericLimits<uint32>::Max() : ((1u << bits) - 1u);
    return maximum == 0 ? 0 : static_cast<uint8>((uint64{value} * 255u + maximum / 2) / maximum);
}

Result<void> DecodePng(Allocator& allocator, Span<const uint8> bytes, const DecodeLimits& limits,
                       DecodeResult& out) noexcept;
Result<void> DecodeJpeg(Allocator& allocator, Span<const uint8> bytes, const DecodeLimits& limits,
                        DecodeResult& out) noexcept;

} // namespace rocks::raster::detail
