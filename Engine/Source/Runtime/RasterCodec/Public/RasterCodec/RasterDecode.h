#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks::raster {

// 메모리에 저장된 픽셀 형식이다. 16비트 채널은 리틀엔디언으로 보관한다.
enum class PixelFormat : uint8 {
    Invalid,
    G8,
    GA8,
    RGBA8,
    G16,
    GA16,
    RGBA16
};

enum class Diagnostic : uint8 {
    None,
    InvalidSource,
    UnsupportedSourceFormat
};

struct DecodeLimits {
    uint32 maxDimension = 16384;
    uint32 maxSlices = 2048;
    uint64 maxPixelBytes = uint64{4} << 30;
};

struct Failure {
    Diagnostic code = Diagnostic::None;
    ErrorCode error = ErrorCode::None;
    uint64 offset = 0;
};

// 픽셀은 위쪽 행부터 빈틈없이 저장한다. allocator는 결과보다 오래 살아야 한다.
struct RasterImage {
    explicit RasterImage(Allocator& allocator) noexcept : pixels(allocator) {
    }

    PixelFormat format = PixelFormat::Invalid;
    uint32 width = 0;
    uint32 height = 0;
    Array<uint8> pixels;
};

struct DecodeResult {
    explicit DecodeResult(Allocator& allocator) noexcept : image(allocator) {
    }

    RasterImage image;
    bool nonSrgbSource = false;
    Failure failure;
};

// PNG 바이트를 디코딩한다. 입력은 빌려 쓰고 중간 버퍼는 allocator로 할당한다.
// 결과 픽셀은 out 생성 시 지정한 allocator를 사용하며 기존 저장 공간을 재사용한다.
// 크기 제한은 최종 픽셀 데이터에 적용되며 입력과 중간 버퍼에는 별도 예산이 필요하다.
// 실패 시 이미지 내용은 비우며 진단과 offset은 out.failure에서 확인한다.
ROCKS_RASTERCODEC_API Result<void> DecodePng(Allocator& allocator, Span<const uint8> bytes,
                                             const DecodeLimits& limits,
                                             DecodeResult& out) noexcept;

// JPEG는 G8 또는 불투명 RGBA8로 디코딩한다. EXIF 방향과 ICC 프로필은 적용하지 않는다.
ROCKS_RASTERCODEC_API Result<void> DecodeJpeg(Allocator& allocator, Span<const uint8> bytes,
                                              const DecodeLimits& limits,
                                              DecodeResult& out) noexcept;

} // namespace rocks::raster
