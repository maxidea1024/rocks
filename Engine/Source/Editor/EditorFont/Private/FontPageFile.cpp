#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontPageFile.h"

#include <Core/Move.h>
#include <ImageCodec/ImageDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <Texture/TextureSource.h>

// Docs/Design/Font 17.7절.
namespace rocks::editor {

namespace {

namespace font_page_file {

constexpr uint32 MaxChannel = 65535;

raster::PixelFormat ToRasterFormat(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
        return raster::PixelFormat::G8;
    case TextureSourceFormat::GA8:
        return raster::PixelFormat::GA8;
    case TextureSourceFormat::RGBA8:
        return raster::PixelFormat::RGBA8;
    case TextureSourceFormat::G16:
        return raster::PixelFormat::G16;
    case TextureSourceFormat::GA16:
        return raster::PixelFormat::GA16;
    case TextureSourceFormat::RGBA16:
        return raster::PixelFormat::RGBA16;
    default:
        return raster::PixelFormat::Invalid;
    }
}

// 채널 하나를 16비트로 읽고 쓴다. 8비트 값은 오가도 그대로다. 16비트는 little-endian이다.
uint32 ReadChannel(const uint8* texel, uint32 channel, uint32 channelBytes) noexcept {
    if (channelBytes == 1) {
        return texel[channel] * 257u;
    }

    return texel[channel * 2] | static_cast<uint32>(texel[channel * 2 + 1]) << 8;
}

void WriteChannel(uint8* texel, uint32 channel, uint32 channelBytes, uint32 value) noexcept {
    if (channelBytes == 1) {
        texel[channel] = static_cast<uint8>((value * 255u + MaxChannel / 2) / MaxChannel);
        return;
    }

    texel[channel * 2] = static_cast<uint8>(value);
    texel[channel * 2 + 1] = static_cast<uint8>(value >> 8);
}

// 알파는 두 채널이나 네 채널 형식의 마지막 채널이다.
bool HasAlpha(raster::PixelFormat format) noexcept {
    return raster::ChannelCount(format) == 2 || raster::ChannelCount(format) == 4;
}

bool IsOpaque(Span<const uint8> pixels, raster::PixelFormat format) noexcept {
    const uint32 texelBytes = raster::PixelBytes(format);
    const uint32 channelBytes = raster::BytesPerChannel(format);
    const uint32 alpha = raster::ChannelCount(format) - 1;
    for (usize at = 0; at < pixels.Size(); at += texelBytes) {
        if (ReadChannel(pixels.Data() + at, alpha, channelBytes) != MaxChannel) {
            return false;
        }
    }

    return true;
}

// from의 화소를 to의 형식으로 바꾼다. to는 알파가 있다. from에 알파가 없으면 불투명하다. 색에서
// 회색으로는 빨강을 쓴다(페이지의 색은 셋이 같다).
void ConvertPixels(Span<const uint8> from, raster::PixelFormat fromFormat, Span<uint8> to,
                   raster::PixelFormat toFormat) noexcept {
    const uint32 fromChannels = raster::ChannelCount(fromFormat);
    const uint32 toChannels = raster::ChannelCount(toFormat);
    const uint32 fromBytes = raster::BytesPerChannel(fromFormat);
    const uint32 toBytes = raster::BytesPerChannel(toFormat);
    const usize count = from.Size() / raster::PixelBytes(fromFormat);
    for (usize index = 0; index < count; ++index) {
        const uint8* source = from.Data() + index * raster::PixelBytes(fromFormat);
        uint8* target = to.Data() + index * raster::PixelBytes(toFormat);
        for (uint32 channel = 0; channel + 1 < toChannels; ++channel) {
            const uint32 color = fromChannels == 4 ? channel : 0;
            WriteChannel(target, channel, toBytes, ReadChannel(source, color, fromBytes));
        }

        WriteChannel(target, toChannels - 1, toBytes,
                     HasAlpha(fromFormat) ? ReadChannel(source, fromChannels - 1, fromBytes)
                                          : MaxChannel);
    }
}

} // namespace font_page_file

} // namespace

using namespace font_page_file;

Result<void> EncodeFontPage(Allocator& allocator, const FontPageShape& shape,
                            Span<const uint8> pixels, Array<uint8>& out) noexcept {
    out.Clear();
    const raster::PixelFormat format = ToRasterFormat(shape.format);
    if (format == raster::PixelFormat::Invalid) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    raster::RasterImage image(allocator);
    image.format = format;
    image.width = shape.width;
    image.height = shape.height;
    if (auto copied = image.pixels.TryAppend(pixels); !copied) {
        return copied;
    }

    return raster::EncodePng(image, allocator, out);
}

Result<FontPageFileCheck> DecodeFontPage(Allocator& allocator, Span<const uint8> file,
                                         StringView path, const FontPageShape& shape,
                                         Array<uint8>& pixels) noexcept {
    using Checked = Result<FontPageFileCheck>;
    pixels.Clear();
    const raster::PixelFormat target = ToRasterFormat(shape.format);
    if (!HasAlpha(target)) {
        return Checked::Failure(ErrorCode::Unsupported);
    }

    const image::ImageFileFormat kind = image::DetectImageFileFormat(file, path);
    if (kind != image::ImageFileFormat::Png && kind != image::ImageFileFormat::Tga) {
        return Checked::Success({.problem = FontPageFileProblem::Unreadable});
    }

    image::ImageDecodeResult decoded(allocator);
    if (auto done = image::DecodeImage(allocator, file, kind, {}, decoded, path); !done) {
        return done.Error() == ErrorCode::OutOfMemory
                   ? Checked::Failure(done.Error())
                   : Checked::Success({.problem = FontPageFileProblem::Unreadable});
    }

    const image::DecodedImage& image = decoded.image;
    FontPageFileCheck check{.width = image.width, .height = image.height};
    const raster::PixelFormat source = ToRasterFormat(image.format);
    if (image.width != shape.width || image.height != shape.height) {
        check.problem = FontPageFileProblem::WrongSize;
    } else if (!HasAlpha(source) || IsOpaque(image.pixels.View(), source)) {
        check.problem = FontPageFileProblem::NoAlpha;
    }

    if (check.problem != FontPageFileProblem::None) {
        return Checked::Success(check);
    }

    if (auto sized =
            pixels.TryResize(usize{shape.width} * shape.height * raster::PixelBytes(target));
        !sized) {
        return Checked::Failure(sized.Error());
    }

    ConvertPixels(image.pixels.View(), source, Span<uint8>(pixels.Data(), pixels.Size()), target);
    return Checked::Success(check);
}

Result<void> ConvertFontPageToRgba8(const FontPageShape& shape, Span<const uint8> pixels,
                                    Array<uint8>& out) noexcept {
    out.Clear();
    const raster::PixelFormat source = ToRasterFormat(shape.format);
    if (source == raster::PixelFormat::Invalid) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize count = usize{shape.width} * shape.height;
    if (count == 0 || pixels.Size() != count * raster::PixelBytes(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr raster::PixelFormat Target = raster::PixelFormat::RGBA8;
    if (auto sized = out.TryResize(count * raster::PixelBytes(Target)); !sized) {
        return sized;
    }

    ConvertPixels(pixels, source, Span<uint8>(out.Data(), out.Size()), Target);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
