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

struct Channels {
    usize count;
    usize bytes;
};

Channels Describe(raster::PixelFormat format) noexcept {
    using raster::PixelFormat;
    switch (format) {
    case PixelFormat::G8:
        return {1, 1};
    case PixelFormat::GA8:
        return {2, 1};
    case PixelFormat::RGBA8:
        return {4, 1};
    case PixelFormat::G16:
        return {1, 2};
    case PixelFormat::GA16:
        return {2, 2};
    case PixelFormat::RGBA16:
        return {4, 2};
    default:
        return {};
    }
}

uint8 Sample(const uint8* pixel, usize index, usize bytes) noexcept {
    if (bytes == 1) {
        return pixel[index];
    }

    // 16비트 채널을 가장 가까운 8비트 값으로 반올림한다. 알파도 같은 규칙을 쓴다.
    return static_cast<uint8>((LoadLittleEndian<uint16>(pixel + index * bytes) + 128u) / 257u);
}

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
    if (auto sized = pixels.TryResize(static_cast<usize>(width) * height * 4); !sized) {
        output.budgetDenied = sized.Error() == ErrorCode::CapacityExceeded;
        return sized;
    }

    for (uint32 y = 0; y < height; ++y) {
        const uint32 top = static_cast<uint32>(uint64{y} * output.height / height);
        const uint32 bottom = static_cast<uint32>(uint64{y + 1} * output.height / height);
        for (uint32 x = 0; x < width; ++x) {
            const uint32 left = static_cast<uint32>(uint64{x} * output.width / width);
            const uint32 right = static_cast<uint32>(uint64{x + 1} * output.width / width);
            uint64 sum[4]{};
            for (uint32 sourceY = top; sourceY < bottom; ++sourceY) {
                for (uint32 sourceX = left; sourceX < right; ++sourceX) {
                    const auto* source = output.rgba.Data() +
                                         (static_cast<usize>(sourceY) * output.width + sourceX) * 4;
                    sum[3] += source[3];
                    for (usize channel = 0; channel < 3; ++channel) {
                        sum[channel] += uint64{source[channel]} * source[3];
                    }
                }
            }

            auto* target = pixels.Data() + (static_cast<usize>(y) * width + x) * 4;
            const uint64 count = uint64{bottom - top} * (right - left);
            target[3] = static_cast<uint8>((sum[3] + count / 2) / count);
            for (usize channel = 0; channel < 3; ++channel) {
                target[channel] =
                    sum[3] ? static_cast<uint8>((sum[channel] + sum[3] / 2) / sum[3]) : 0;
            }
        }
    }

    output.rgba = Move(pixels);
    output.width = width;
    output.height = height;
    return Result<void>::Success();
}

} // namespace

Result<void> DecodeRemoteImage(const RemoteImageOptions& options,
                               RemoteImagePixels& output) noexcept {
    const auto encoded = output.encoded.View();
    output.budgetDenied = false;
    output.rgba.Empty();
    output.width = output.height = 0;
    if (encoded.Size() < 2) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const raster::DecodeLimits limits{options.maxDimension, 1, options.maxPixelBytes};
    DecodeScratch scratch(*output.budget);
    raster::DecodeResult decoded(*output.budget);
    Result<void> result = Result<void>::Failure(ErrorCode::Unsupported);
    if (encoded[0] == 0x89 && encoded[1] == 'P') {
        result = raster::DecodePng(scratch, encoded, limits, decoded);
    } else if (encoded[0] == 0xff && encoded[1] == 0xd8) {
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
    if (area > options.maxPixelBytes / 4 || area > NumericLimits<usize>::Max() / 4) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (source.format == raster::PixelFormat::RGBA8) {
        output.rgba = Move(source.pixels);
    } else {
        const Channels channels = Describe(source.format);
        if (channels.count == 0) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto pixels = output.rgba.TryAppendUninitialized(static_cast<usize>(area) * 4);
        if (!pixels) {
            output.budgetDenied = pixels.Error() == ErrorCode::CapacityExceeded;
            return Result<void>::Failure(pixels.Error());
        }

        const uint8* in = source.pixels.Data();
        uint8* out = pixels.Value().Data();
        for (usize i = 0; i < area; ++i) {
            out[0] = Sample(in, 0, channels.bytes);
            out[1] = channels.count == 4 ? Sample(in, 1, channels.bytes) : out[0];
            out[2] = channels.count == 4 ? Sample(in, 2, channels.bytes) : out[0];
            out[3] = channels.count == 1 ? 255 : Sample(in, channels.count - 1, channels.bytes);
            in += channels.count * channels.bytes;
            out += 4;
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
