#include "AgentPicture.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ImageCodec/ImageDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <RasterCodec/RasterResize.h>

namespace rocks::editor {

namespace {

constexpr usize Channels = 4;
constexpr uint8 Opaque = 255;
constexpr uint32 MaxDecodedSide = 16384;
constexpr uint64 MaxDecodedBytes = uint64{1} << 30;
// 너무 큰 PNG를 다시 만들 때 한 변을 줄이는 비율이다.
constexpr float ShrinkStep = 0.75f;
constexpr uint32 MinSide = 64;
// 이보다 어두우면 검은 것으로 본다. 톤 매핑의 흔들림을 넘는 값이다.
constexpr uint8 BlackLimit = 4;

struct SourceLayout {
    uint32 channels = 0;
    uint32 channelBytes = 0;
};

SourceLayout LayoutOf(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
        return {1, 1};
    case TextureSourceFormat::GA8:
        return {2, 1};
    case TextureSourceFormat::RGBA8:
        return {4, 1};
    case TextureSourceFormat::G16:
        return {1, 2};
    case TextureSourceFormat::GA16:
        return {2, 2};
    case TextureSourceFormat::RGBA16:
        return {4, 2};
    default:
        return {};
    }
}

} // namespace

bool IsAgentPicturePath(StringView path) noexcept {
    for (const StringView extension :
         {".png", ".jpg", ".jpeg", ".bmp", ".tga", ".tif", ".tiff", ".psd", ".webp"}) {
        if (path.ByteCount() > extension.ByteCount() &&
            EqualsIgnoringAsciiCase(
                path.SliceBytes(path.ByteCount() - extension.ByteCount(), extension.ByteCount()),
                extension)) {
            return true;
        }
    }

    return false;
}

Result<void> ReadAgentPicture(Allocator& allocator, Span<const uint8> file, StringView path,
                              raster::RasterImage& out) noexcept {
    image::ImageDecodeResult decoded(allocator);
    if (auto read = image::DecodeImage(
            allocator, file, image::ImageFileFormat::Unknown,
            {.maxDimension = MaxDecodedSide, .maxSlices = 1, .maxPixelBytes = MaxDecodedBytes},
            decoded, path);
        !read) {
        return read;
    }

    const image::DecodedImage& source = decoded.image;
    const SourceLayout layout = LayoutOf(source.format);
    if (layout.channels == 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize count = usize{source.width} * source.height;
    if (auto sized = out.pixels.TryResize(count * Channels); !sized) {
        return sized;
    }

    // 16비트는 리틀엔디언이라 위 byte가 뒤에 있다.
    const auto channel = [&source, &layout](usize index) noexcept {
        return source.pixels[(index + 1) * layout.channelBytes - 1];
    };
    const bool gray = layout.channels < Channels;
    for (usize pixel = 0; pixel < count; ++pixel) {
        const usize from = pixel * layout.channels;
        uint8* const to = out.pixels.Data() + pixel * Channels;
        to[0] = channel(from);
        to[1] = gray ? to[0] : channel(from + 1);
        to[2] = gray ? to[0] : channel(from + 2);
        to[3] = layout.channels == 1 ? Opaque : channel(from + layout.channels - 1);
    }

    out.format = raster::PixelFormat::RGBA8;
    out.width = source.width;
    out.height = source.height;
    return Result<void>::Success();
}

bool IsBlackAgentPicture(const raster::RasterImage& image) noexcept {
    for (usize pixel = 0; pixel + Channels <= image.pixels.Size(); pixel += Channels) {
        const uint8 brightest = math::Max(
            image.pixels[pixel], math::Max(image.pixels[pixel + 1], image.pixels[pixel + 2]));
        if (brightest > BlackLimit) {
            return false;
        }
    }

    return true;
}

Result<void> ShrinkAgentPicture(Allocator& allocator, const raster::RasterImage& image,
                                uint32 maxSide, raster::RasterImage& out) noexcept {
    const uint32 side = math::Max(image.width, image.height);
    const float scale =
        side > maxSide ? static_cast<float>(maxSide) / static_cast<float>(side) : 1.0f;
    const auto shrunk = [scale](uint32 length) noexcept {
        const auto rounded = static_cast<uint32>(static_cast<float>(length) * scale + 0.5f);
        return math::Clamp(rounded, uint32{1}, math::Max(length, uint32{1}));
    };
    return raster::ShrinkRgba8(image, {.width = image.width, .height = image.height},
                               shrunk(image.width), shrunk(image.height), allocator, out);
}

Result<void> WriteAgentPicture(Allocator& allocator, const raster::RasterImage& image,
                               uint32 maxSide, Array<uint8>& png) noexcept {
    for (uint32 side = maxSide;;
         side = static_cast<uint32>(static_cast<float>(side) * ShrinkStep)) {
        raster::RasterImage shrunk(allocator);
        if (auto made = ShrinkAgentPicture(allocator, image, side, shrunk); !made) {
            return made;
        }

        png.Clear();
        auto written = raster::EncodePng(shrunk, allocator, png);
        if (!written || png.Size() <= AgentPictureMaxBytes || side <= MinSide) {
            return written;
        }

        // 원본이 상한보다 작았으면 지금 크기에서 줄이기 시작한다.
        side = math::Min(side, math::Max(shrunk.width, shrunk.height));
    }
}

} // namespace rocks::editor
