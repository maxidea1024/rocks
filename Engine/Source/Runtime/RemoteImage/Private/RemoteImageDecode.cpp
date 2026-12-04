#include "RemoteImageDecode.h"

#include <Base/Endian.h>
#include <Base/NumericLimits.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::image::detail {

namespace {

// zlib/libjpeg의 C 할당 콜백은 실패를 nullptr로만 보고한다. 실제 예산 거부를 기록해
// 손상된 이미지, 형식별 크기 제한, 시스템 메모리 부족으로 캐시를 축출하지 않는다.
class DecodeScratch final : public Allocator {
public:
    explicit DecodeScratch(BudgetAllocator& budget) noexcept : budget_(budget) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        auto result = budget_.Allocate(bytes, alignment, tag);
        if (!result && result.Error() == ErrorCode::CapacityExceeded) {
            denied_ = true;
        }

        return result;
    }

    Result<void> Deallocate(void* address) noexcept override {
        return budget_.Deallocate(address);
    }

    bool BudgetDenied() const noexcept {
        return denied_;
    }

private:
    BudgetAllocator& budget_;
    bool denied_ = false;
};

// 출력은 RGBA8이다.
constexpr usize RgbaChannels = 4;
// RGBA에서 알파 칸의 위치(앞의 세 칸이 색)다.
constexpr usize AlphaIndex = 3;
constexpr uint8 OpaqueAlpha = 255;
// 16비트 → 8비트 반올림: (v + 128) / 257은 v × 255 / 65535의 가장 가까운 정수다.
constexpr uint32 Rounding16To8 = 128;
constexpr uint32 Divisor16To8 = 257;
// 형식 판별에 보는 앞 두 바이트(PNG 0x89 'P', JPEG SOI 0xFF 0xD8)다.
constexpr usize SignatureBytes = 2;
constexpr uint8 PngSignature0 = 0x89;
constexpr uint8 PngSignature1 = 'P';
constexpr uint8 JpegSignature0 = 0xff;
constexpr uint8 JpegSignature1 = 0xd8;

uint8 Sample(const uint8* pixel, usize index, usize bytes) noexcept {
    if (bytes == 1) {
        return pixel[index];
    }

    // 16비트 채널을 가장 가까운 8비트 값으로 반올림한다. 알파도 같은 규칙을 쓴다.
    return static_cast<uint8>((LoadLittleEndian<uint16>(pixel + index * bytes) + Rounding16To8) /
                              Divisor16To8);
}

} // namespace

Result<void> MakeThumbnail(uint32 limit, RemoteImagePixels& output) noexcept {
    const uint32 longest = output.width > output.height ? output.width : output.height;
    if (!limit || longest <= limit) {
        return Result<void>::Success();
    }

    const uint32 scaledWidth = static_cast<uint32>(uint64{output.width} * limit / longest);
    const uint32 scaledHeight = static_cast<uint32>(uint64{output.height} * limit / longest);
    const uint32 width = scaledWidth ? scaledWidth : 1;
    const uint32 height = scaledHeight ? scaledHeight : 1;
    Array<uint8> pixels(*output.budget);
    if (auto sized = pixels.TryResize(static_cast<usize>(width) * height * RgbaChannels); !sized) {
        output.budgetDenied = sized.Error() == ErrorCode::CapacityExceeded;
        return sized;
    }

    for (uint32 y = 0; y < height; ++y) {
        const uint32 top = static_cast<uint32>(uint64{y} * output.height / height);
        const uint32 bottom = static_cast<uint32>(uint64{y + 1} * output.height / height);
        for (uint32 x = 0; x < width; ++x) {
            const uint32 left = static_cast<uint32>(uint64{x} * output.width / width);
            const uint32 right = static_cast<uint32>(uint64{x + 1} * output.width / width);
            uint64 sum[RgbaChannels]{};
            for (uint32 sourceY = top; sourceY < bottom; ++sourceY) {
                for (uint32 sourceX = left; sourceX < right; ++sourceX) {
                    const auto* source =
                        output.rgba.Data() +
                        (static_cast<usize>(sourceY) * output.width + sourceX) * RgbaChannels;
                    sum[AlphaIndex] += source[AlphaIndex];
                    for (usize channel = 0; channel < AlphaIndex; ++channel) {
                        sum[channel] += uint64{source[channel]} * source[AlphaIndex];
                    }
                }
            }

            auto* target = pixels.Data() + (static_cast<usize>(y) * width + x) * RgbaChannels;
            const uint64 count = uint64{bottom - top} * (right - left);
            target[AlphaIndex] = static_cast<uint8>((sum[AlphaIndex] + count / 2) / count);
            for (usize channel = 0; channel < AlphaIndex; ++channel) {
                target[channel] =
                    sum[AlphaIndex]
                        ? static_cast<uint8>((sum[channel] + sum[AlphaIndex] / 2) / sum[AlphaIndex])
                        : 0;
            }
        }
    }

    output.rgba = Move(pixels);
    output.width = width;
    output.height = height;
    return Result<void>::Success();
}

Result<void> ConvertToRgba8(raster::PixelFormat format, Span<const uint8> source, usize area,
                            Span<uint8> out) noexcept {
    const usize channels = raster::ChannelCount(format);
    const usize bytes = raster::BytesPerChannel(format);
    if (channels == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (source.Size() / (channels * bytes) < area || out.Size() / RgbaChannels < area) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint8* in = source.Data();
    uint8* pixel = out.Data();
    const bool color = channels == RgbaChannels;
    for (usize i = 0; i < area; ++i) {
        pixel[0] = Sample(in, 0, bytes);
        pixel[1] = color ? Sample(in, 1, bytes) : pixel[0];
        pixel[2] = color ? Sample(in, 2, bytes) : pixel[0];
        pixel[AlphaIndex] = channels == 1 ? OpaqueAlpha : Sample(in, channels - 1, bytes);
        in += channels * bytes;
        pixel += RgbaChannels;
    }

    return Result<void>::Success();
}

Result<void> DecodeRemoteImage(const RemoteImageOptions& options,
                               RemoteImagePixels& output) noexcept {
    const auto encoded = output.encoded.View();
    output.budgetDenied = false;
    output.rgba.Empty();
    output.width = output.height = 0;
    if (encoded.Size() < SignatureBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const raster::DecodeLimits limits{options.maxDimension, options.maxPixelBytes};
    DecodeScratch scratch(*output.budget);
    raster::DecodeResult decoded(*output.budget);
    Result<void> result = Result<void>::Failure(ErrorCode::Unsupported);
    if (encoded[0] == PngSignature0 && encoded[1] == PngSignature1) {
        result = raster::DecodePng(scratch, encoded, limits, decoded);
    } else if (encoded[0] == JpegSignature0 && encoded[1] == JpegSignature1) {
        result = raster::DecodeJpeg(scratch, encoded, limits, decoded);
    }

    if (!result) {
        output.budgetDenied =
            scratch.BudgetDenied() || (result.Error() == ErrorCode::CapacityExceeded &&
                                       decoded.failure.code == raster::Diagnostic::None);
        if (output.budgetDenied) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        return result;
    }

    auto& source = decoded.image;
    const uint64 area = uint64{source.width} * source.height;
    if (area > options.maxPixelBytes / RgbaChannels ||
        area > NumericLimits<usize>::Max() / RgbaChannels) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (source.format == raster::PixelFormat::RGBA8) {
        output.rgba = Move(source.pixels);
    } else {
        if (raster::ChannelCount(source.format) == 0) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto pixels = output.rgba.TryAppendUninitialized(static_cast<usize>(area) * RgbaChannels);
        if (!pixels) {
            output.budgetDenied = pixels.Error() == ErrorCode::CapacityExceeded;
            return Result<void>::Failure(pixels.Error());
        }

        if (auto converted = ConvertToRgba8(source.format, source.pixels.View(),
                                            static_cast<usize>(area), pixels.Value());
            !converted) {
            return converted;
        }
    }

    output.width = source.width;
    output.height = source.height;
    if (auto scaled = MakeThumbnail(options.maxOutputDimension, output); !scaled) {
        return scaled;
    }

    output.encoded.Empty();
    return Result<void>::Success();
}

} // namespace rocks::image::detail
