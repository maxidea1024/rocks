#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetPixels.h"

#include <Core/Math/Float16.h>
#include <ImageCodec/ImageEncode.h>
#include <Platform/Memory.h>
#include <RasterCodec/RasterEncode.h>
#include <Texture/TextureSource.h>

// Docs/Design/RenderTargetTexture.ko.md 8.1·8.2절.
namespace rocks::editor {

namespace {

// 읽은 texel을 원본 texel로 바꾸는 방법이다.
enum class TexelStep : uint8 {
    Copy,
    // RG8 → RGBA8.
    WidenBytes,
    // RG16Float → RGBA16F.
    WidenHalves,
    // RG32Float → RGBA32F.
    WidenFloats,
    // RGB10A2 → RGBA16.
    UnpackTenBits
};

struct FormatRow {
    graphics::PixelFormat format;
    uint32 texelBytes;
    TexelStep step;
    RenderTargetSourceFormat source;
};

constexpr FormatRow FormatRows[] = {
    {graphics::PixelFormat::R8Unorm,
     1,
     TexelStep::Copy,
     {TextureSourceFormat::G8, TextureCompressionSettings::Default, false}},
    {graphics::PixelFormat::RG8Unorm,
     2,
     TexelStep::WidenBytes,
     {TextureSourceFormat::RGBA8, TextureCompressionSettings::Default, false}},
    {graphics::PixelFormat::RGBA8Unorm,
     4,
     TexelStep::Copy,
     {TextureSourceFormat::RGBA8, TextureCompressionSettings::Default, false}},
    {graphics::PixelFormat::RGBA8UnormSrgb,
     4,
     TexelStep::Copy,
     {TextureSourceFormat::RGBA8, TextureCompressionSettings::Default, true}},
    {graphics::PixelFormat::R16Float,
     2,
     TexelStep::Copy,
     {TextureSourceFormat::R16F, TextureCompressionSettings::HalfFloat, false}},
    {graphics::PixelFormat::RG16Float,
     4,
     TexelStep::WidenHalves,
     {TextureSourceFormat::RGBA16F, TextureCompressionSettings::HDR, false}},
    {graphics::PixelFormat::RGBA16Float,
     8,
     TexelStep::Copy,
     {TextureSourceFormat::RGBA16F, TextureCompressionSettings::HDR, false}},
    {graphics::PixelFormat::R32Float,
     4,
     TexelStep::Copy,
     {TextureSourceFormat::R32F, TextureCompressionSettings::HalfFloat, false}},
    {graphics::PixelFormat::RG32Float,
     8,
     TexelStep::WidenFloats,
     {TextureSourceFormat::RGBA32F, TextureCompressionSettings::HDR, false}},
    {graphics::PixelFormat::RGBA32Float,
     16,
     TexelStep::Copy,
     {TextureSourceFormat::RGBA32F, TextureCompressionSettings::HDR, false}},
    {graphics::PixelFormat::RGB10A2Unorm,
     4,
     TexelStep::UnpackTenBits,
     {TextureSourceFormat::RGBA16, TextureCompressionSettings::Default, false}},
};

const FormatRow* FindFormatRow(graphics::PixelFormat format) noexcept {
    for (const FormatRow& row : FormatRows) {
        if (row.format == format) {
            return &row;
        }
    }

    return nullptr;
}

// 두 채널 texel 뒤에 0과 opaque를 붙인다.
template <class Channel>
void WidenPairs(const uint8* from, uint8* to, usize count, Channel opaque) noexcept {
    const Channel rest[] = {Channel{}, opaque};
    for (usize texel = 0; texel < count; ++texel) {
        platform::MemoryCopy(to, from, sizeof(Channel) * 2);
        platform::MemoryCopy(to + sizeof(Channel) * 2, rest, sizeof(rest));
        from += sizeof(Channel) * 2;
        to += sizeof(Channel) * 4;
    }
}

void UnpackTenBitTexels(const uint8* from, uint8* to, usize count) noexcept {
    constexpr uint32 Mask = 1023;
    constexpr uint32 Full = 65535;
    // 2 bit의 0–3을 16 bit 전체 범위로 넓힌다.
    constexpr uint32 AlphaScale = Full / 3;
    for (usize texel = 0; texel < count; ++texel) {
        uint32 packed = 0;
        platform::MemoryCopy(&packed, from, sizeof(packed));
        uint16 channels[4];
        for (uint32 channel = 0; channel < 3; ++channel) {
            const uint32 value = (packed >> (channel * 10)) & Mask;
            channels[channel] = static_cast<uint16>((value * Full + Mask / 2) / Mask);
        }

        channels[3] = static_cast<uint16>((packed >> 30) * AlphaScale);
        platform::MemoryCopy(to, channels, sizeof(channels));
        from += sizeof(packed);
        to += sizeof(channels);
    }
}

// image의 형식 줄을 찾고 크기를 본다.
Result<const FormatRow*> CheckImage(const RenderTargetRead& image) noexcept {
    const FormatRow* row = FindFormatRow(image.format);
    if (row == nullptr) {
        return Result<const FormatRow*>::Failure(ErrorCode::Unsupported);
    }

    const uint64 rowBytes = static_cast<uint64>(image.width) * row->texelBytes;
    if (image.width == 0 || image.height == 0 || image.rowBytes != rowBytes ||
        image.pixels.View().Size() != rowBytes * image.height) {
        return Result<const FormatRow*>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<const FormatRow*>::Success(row);
}

raster::PixelFormat PngFormatOf(TextureSourceFormat source) noexcept {
    switch (source) {
    case TextureSourceFormat::G8:
        return raster::PixelFormat::G8;
    case TextureSourceFormat::RGBA8:
        return raster::PixelFormat::RGBA8;
    case TextureSourceFormat::RGBA16:
        return raster::PixelFormat::RGBA16;
    default:
        return raster::PixelFormat::Invalid;
    }
}

Result<void> EncodePngFile(Allocator& allocator, const RenderTargetRead& image,
                           raster::PixelFormat format, Array<uint8>& out) noexcept {
    raster::RasterImage png(allocator);
    png.format = format;
    png.width = image.width;
    png.height = image.height;
    if (auto filled = AppendRenderTargetTexels(image, png.pixels); !filled) {
        return filled;
    }

    return raster::EncodePng(png, allocator, out);
}

// 있는 채널만 plane으로 나눠 쓴다.
Result<void> EncodeExrFile(Allocator& allocator, const RenderTargetRead& image, bool isHalf,
                           uint32 texelBytes, Array<uint8>& out) noexcept {
    constexpr StringView Names[] = {"R", "G", "B", "A"};
    const uint32 channelBytes = isHalf ? sizeof(uint16) : sizeof(float);
    const uint32 channelCount = texelBytes / channelBytes;
    const usize texels = static_cast<usize>(image.width) * image.height;
    const usize planeBytes = texels * channelBytes;
    Array<uint8> planes(allocator);
    if (auto sized = planes.TryResize(planeBytes * channelCount); !sized) {
        return sized;
    }

    const uint8* from = image.pixels.View().Data();
    for (uint32 channel = 0; channel < channelCount; ++channel) {
        uint8* to = planes.Data() + planeBytes * channel;
        for (usize texel = 0; texel < texels; ++texel) {
            platform::MemoryCopy(to + texel * channelBytes,
                                 from + texel * texelBytes + channel * channelBytes, channelBytes);
        }
    }

    image::ExrChannelWrite channels[4];
    for (uint32 channel = 0; channel < channelCount; ++channel) {
        channels[channel].name = Names[channel];
        channels[channel].type = isHalf ? image::ExrPixelType::Half : image::ExrPixelType::Float;
        channels[channel].data =
            Span<const uint8>(planes.Data() + planeBytes * channel, planeBytes);
    }

    image::ExrWriteImage exr;
    exr.width = static_cast<int32>(image.width);
    exr.height = static_cast<int32>(image.height);
    exr.compression = image::ExrCompression::Zip;
    exr.channels = Span<const image::ExrChannelWrite>(channels, channelCount);
    return image::EncodeExr(allocator, exr, out);
}

bool IsHalfFormat(graphics::PixelFormat format) noexcept {
    return format == graphics::PixelFormat::R16Float ||
           format == graphics::PixelFormat::RG16Float ||
           format == graphics::PixelFormat::RGBA16Float;
}

} // namespace

Result<RenderTargetSourceFormat> RenderTargetSourceFormatOf(graphics::PixelFormat format) noexcept {
    const FormatRow* row = FindFormatRow(format);
    return row != nullptr ? Result<RenderTargetSourceFormat>::Success(row->source)
                          : Result<RenderTargetSourceFormat>::Failure(ErrorCode::Unsupported);
}

Result<void> AppendRenderTargetTexels(const RenderTargetRead& image, Array<uint8>& out) noexcept {
    auto found = CheckImage(image);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const FormatRow& row = *found.Value();
    const Span<const uint8> pixels = image.pixels.View();
    if (row.step == TexelStep::Copy) {
        return out.TryAppend(pixels);
    }

    const usize texels = static_cast<usize>(image.width) * image.height;
    const usize start = out.Size();
    const usize added = texels * TextureSourceTexelBytes(row.source.source);
    if (auto sized = out.TryResize(start + added); !sized) {
        return sized;
    }

    uint8* to = out.Data() + start;
    switch (row.step) {
    case TexelStep::WidenBytes:
        WidenPairs<uint8>(pixels.Data(), to, texels, 255);
        break;
    case TexelStep::WidenHalves:
        WidenPairs<uint16>(pixels.Data(), to, texels, platform::PlatformMath::FloatToHalf(1.0f));
        break;
    case TexelStep::WidenFloats:
        WidenPairs<float>(pixels.Data(), to, texels, 1.0f);
        break;
    case TexelStep::UnpackTenBits:
        UnpackTenBitTexels(pixels.Data(), to, texels);
        break;
    case TexelStep::Copy:
        break;
    }

    return Result<void>::Success();
}

StringView RenderTargetFileExtension(graphics::PixelFormat format) noexcept {
    const FormatRow* row = FindFormatRow(format);
    if (row == nullptr) {
        return {};
    }

    return PngFormatOf(row->source.source) != raster::PixelFormat::Invalid ? StringView("png")
                                                                           : StringView("exr");
}

Result<void> EncodeRenderTargetFile(Allocator& allocator, const RenderTargetRead& image,
                                    Array<uint8>& out) noexcept {
    out.Clear();
    auto found = CheckImage(image);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const FormatRow& row = *found.Value();
    const raster::PixelFormat png = PngFormatOf(row.source.source);
    return png != raster::PixelFormat::Invalid
               ? EncodePngFile(allocator, image, png, out)
               : EncodeExrFile(allocator, image, IsHalfFormat(row.format), row.texelBytes, out);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
