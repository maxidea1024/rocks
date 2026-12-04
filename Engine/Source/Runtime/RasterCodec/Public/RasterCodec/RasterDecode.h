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

// 형식의 채널 수(G 1, GA 2, RGBA 4)와 채널 하나의 바이트(8비트 1, 16비트 2), 픽셀 하나의 바이트다.
// Invalid는 모두 0이다.
constexpr uint32 ChannelCount(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::G8:
    case PixelFormat::G16:
        return 1;
    case PixelFormat::GA8:
    case PixelFormat::GA16:
        return 2;
    case PixelFormat::RGBA8:
    case PixelFormat::RGBA16:
        return 4;
    default:
        return 0;
    }
}

constexpr uint32 BytesPerChannel(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::G8:
    case PixelFormat::GA8:
    case PixelFormat::RGBA8:
        return 1;
    case PixelFormat::G16:
    case PixelFormat::GA16:
    case PixelFormat::RGBA16:
        return 2;
    default:
        return 0;
    }
}

constexpr uint32 PixelBytes(PixelFormat format) noexcept {
    return ChannelCount(format) * BytesPerChannel(format);
}

enum class Diagnostic : uint8 {
    None,
    InvalidSource,
    UnsupportedSourceFormat
};

// 디코드 결과의 기본 상한이다(가로·세로 한 변, 최종 픽셀 바이트).
inline constexpr uint32 RasterDefaultMaxDimension = 16384;
inline constexpr uint64 RasterDefaultMaxPixelBytes = uint64{4} << 30;

// 결과 이미지에 적용하는 한도다(넘으면 InvalidSource · CapacityExceeded). PNG·JPEG는 2D 한 장이라
// 슬라이스 한도가 없다(여러 장 형식은 ImageCodec이 따로 본다).
struct DecodeLimits {
    uint32 maxDimension = RasterDefaultMaxDimension;
    uint64 maxPixelBytes = RasterDefaultMaxPixelBytes;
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
// 실패 시 이미지 내용은 비우며 진단과 offset은 out.failure에서 확인한다. sRGB가 아닌 원본
// (gAMA·iCCP 등)은 성공하되 out.nonSrgbSource를 세운다(보고는 호출자 몫).
// 오류: 깨진 바이트는 CorruptData(InvalidSource), 지원하지 않는 변형은 Unsupported
// (UnsupportedSourceFormat), 한도 초과는 CapacityExceeded, 할당 실패는 OutOfMemory다.
//
// 사용 예:
//   raster::DecodeResult decoded(allocator);
//   if (auto png = raster::DecodePng(scratch, bytes, {}, decoded); !png) { return png; }
//   // decoded.image.format·width·height·pixels
ROCKS_RASTERCODEC_API Result<void> DecodePng(Allocator& allocator, Span<const uint8> bytes,
                                             const DecodeLimits& limits,
                                             DecodeResult& out) noexcept;

// JPEG는 G8 또는 불투명 RGBA8로 디코딩한다. EXIF 방향과 ICC 프로필은 적용하지 않는다. 오류는
// DecodePng와 같다.
ROCKS_RASTERCODEC_API Result<void> DecodeJpeg(Allocator& allocator, Span<const uint8> bytes,
                                              const DecodeLimits& limits,
                                              DecodeResult& out) noexcept;

} // namespace rocks::raster
