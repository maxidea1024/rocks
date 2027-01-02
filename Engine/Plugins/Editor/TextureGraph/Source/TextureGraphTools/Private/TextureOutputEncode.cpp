#include "Nodes/TexturePixels.h"

#include <Core/Math/Float16.h>
#include <TextureGraphTools/TextureOutputEncode.h>
#include <string.h>

// 출력 그림을 텍스처 원본 byte로 바꾼다(Docs/Design/TextureGraph.ko.md 6.2절).
namespace rocks::texturegraph {

namespace {

constexpr usize ColorBytes = 4;
constexpr usize GrayBytes = 1;
constexpr usize HalfColorBytes = 4 * sizeof(uint16);

uint8 EncodeUnorm8(float value) noexcept {
    return static_cast<uint8>(Saturate(value) * 255.0f + 0.5f);
}

uint16 EncodeHalf(float value) noexcept {
    return math::IsNaN(value) ? uint16{0} : Float16::FromFloatClamped(value).bits;
}

void WriteColor(const LinearColor& color, bool srgb, uint8* out) noexcept {
    const LinearColor clamped(Saturate(color.r), Saturate(color.g), Saturate(color.b),
                              Saturate(color.a));
    if (srgb) {
        const Color encoded = clamped.ToSRGB();
        out[0] = encoded.r;
        out[1] = encoded.g;
        out[2] = encoded.b;
        out[3] = encoded.a;
        return;
    }

    out[0] = EncodeUnorm8(clamped.r);
    out[1] = EncodeUnorm8(clamped.g);
    out[2] = EncodeUnorm8(clamped.b);
    out[3] = EncodeUnorm8(clamped.a);
}

void WriteHalfColor(const LinearColor& color, uint8* out) noexcept {
    const uint16 channels[] = {EncodeHalf(color.r), EncodeHalf(color.g), EncodeHalf(color.b),
                               EncodeHalf(color.a)};
    static_assert(sizeof(channels) == HalfColorBytes);
    memcpy(out, channels, sizeof(channels));
}

} // namespace

TextureOutputFormat TextureOutputFormatOf(TextureOutputKind kind) noexcept {
    switch (kind) {
    case TextureOutputKind::Mask:
        return {TextureSourceFormat::RGBA8, TextureCompressionSettings::Masks, false};
    case TextureOutputKind::NormalMap:
        return {TextureSourceFormat::RGBA8, TextureCompressionSettings::Normalmap, false};
    case TextureOutputKind::Grayscale:
        return {TextureSourceFormat::G8, TextureCompressionSettings::Grayscale, false};
    case TextureOutputKind::Hdr:
        return {TextureSourceFormat::RGBA16F, TextureCompressionSettings::HDR, false};
    default:
        return {};
    }
}

Result<void> EncodeTextureOutput(const TextureImage& image, uint32 width, uint32 height,
                                 const TextureOutputFormat& format, Array<uint8>& out) noexcept {
    out.Clear();
    const bool sized = image.IsConstant() || (image.Width() == width && image.Height() == height);
    const usize texelBytes = format.source == TextureSourceFormat::RGBA8     ? ColorBytes
                             : format.source == TextureSourceFormat::G8      ? GrayBytes
                             : format.source == TextureSourceFormat::RGBA16F ? HalfColorBytes
                                                                             : 0;
    if (image.IsEmpty() || !sized || width == 0 || height == 0 || texelBytes == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = out.TryResize(static_cast<usize>(width) * height * texelBytes); !resized) {
        return resized;
    }

    const TexturePixelReader reader(image);
    uint8* target = out.Data();
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x, target += texelBytes) {
            const LinearColor& color = reader.At(x, y);
            if (format.source == TextureSourceFormat::G8) {
                *target = EncodeUnorm8(color.r);
            } else if (format.source == TextureSourceFormat::RGBA16F) {
                WriteHalfColor(color, target);
            } else {
                WriteColor(color, format.srgb, target);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::texturegraph
