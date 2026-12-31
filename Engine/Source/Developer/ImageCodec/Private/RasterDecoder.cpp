#include "ImageCodecInternal.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::image::detail {

namespace {

TextureSourceFormat ImportFormat(raster::PixelFormat format) noexcept {
    switch (format) {
    case raster::PixelFormat::G8:
        return TextureSourceFormat::G8;
    case raster::PixelFormat::GA8:
        return TextureSourceFormat::GA8;
    case raster::PixelFormat::RGBA8:
        return TextureSourceFormat::RGBA8;
    case raster::PixelFormat::G16:
        return TextureSourceFormat::G16;
    case raster::PixelFormat::GA16:
        return TextureSourceFormat::GA16;
    case raster::PixelFormat::RGBA16:
        return TextureSourceFormat::RGBA16;
    default:
        return TextureSourceFormat::Invalid;
    }
}

AssetDiagnosticCode ImportDiagnostic(raster::Diagnostic code) noexcept {
    switch (code) {
    case raster::Diagnostic::InvalidSource:
        return AssetDiagnosticCode::InvalidSource;
    case raster::Diagnostic::UnsupportedSourceFormat:
        return AssetDiagnosticCode::UnsupportedSourceFormat;
    default:
        return AssetDiagnosticCode::None;
    }
}

using Decoder = decltype(&raster::DecodePng);

Result<void> Decode(Decoder decoder, Allocator& allocator, Span<const uint8> file,
                    const ImageDecodeLimits& limits, ImageDecodeResult& out) noexcept {
    raster::DecodeResult decoded(out.image.pixels.GetAllocator());
    // 기존 결과의 저장 공간을 재사용하고 실패 시에도 같은 allocator로 돌려준다.
    decoded.image.pixels = Move(out.image.pixels);
    // PNG·JPEG는 한 장이다 — 슬라이스 한도 0은 그 한 장도 받지 않는다는 뜻이다.
    if (limits.maxSlices == 0) {
        return Fail(out, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded, 0);
    }

    const raster::DecodeLimits rasterLimits{limits.maxDimension, limits.maxPixelBytes};
    auto result = decoder(allocator, file, rasterLimits, decoded);
    out.image.pixels = Move(decoded.image.pixels);
    if (!result) {
        return Fail(out, ImportDiagnostic(decoded.failure.code), decoded.failure.error,
                    decoded.failure.offset);
    }

    out.image.format = ImportFormat(decoded.image.format);
    if (out.image.format == TextureSourceFormat::Invalid) {
        // 런타임 해독기가 가져오기 형식에 없는 픽셀 형식을 돌려줬다 — 조용히 넘기지 않는다.
        return Fail(out, AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported, 0);
    }

    out.image.width = decoded.image.width;
    out.image.height = decoded.image.height;
    if (decoded.nonSrgbSource) {
        return Warn(out, AssetDiagnosticCode::NonSrgbSource, 0);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> DecodePng(Allocator& allocator, Span<const uint8> file,
                       const ImageDecodeLimits& limits, ImageDecodeResult& out) noexcept {
    return Decode(raster::DecodePng, allocator, file, limits, out);
}

Result<void> DecodeJpeg(Allocator& allocator, Span<const uint8> file,
                        const ImageDecodeLimits& limits, ImageDecodeResult& out) noexcept {
    return Decode(raster::DecodeJpeg, allocator, file, limits, out);
}

} // namespace rocks::image::detail
