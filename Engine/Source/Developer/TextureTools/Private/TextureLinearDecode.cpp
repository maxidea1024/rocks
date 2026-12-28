#include <Core/Math/Float16.h>
#include <DeterministicMath/DeterministicMath.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/Texture.h>
#include <Texture/TextureBlockDecode.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureBlockEncode.h>
#include <TextureTools/TextureLinearDecode.h>
#include <string.h>

// 텍스처 선형 풀기 구현이다(Docs/Design/AssetSystem 12.17.7절 "선형 풀기").
namespace rocks {

namespace texture_linear_decode {

namespace {

using graphics::PixelFormat;

// 8·16비트 정수 성분의 최댓값이다.
constexpr float Unorm8Max = 255.0f;
constexpr float Unorm16Max = 65535.0f;
constexpr float EacR11Max = static_cast<float>(TextureEacR11Max);

// RGBA 채널 수다(네 채널 형식의 texel·BC6H half 블록 출력).
constexpr uint32 RgbaChannels = 4;

// 비압축 형식의 texel 배치다(성분 수·성분 형식·BGRA 순서).
enum class Component : uint8 {
    Unorm8,
    Unorm16,
    Half,
    Float,
};

struct PlainLayout {
    uint32 channels = 0;
    Component component = Component::Unorm8;
    bool bgra = false;
    bool srgb = false;
};

// 블록 형식이다.
struct BlockLayout {
    TextureBlockFormat format = TextureBlockFormat::Bc1;
    bool srgb = false;
};

bool PlainLayoutOf(PixelFormat format, PlainLayout& out) noexcept {
    switch (format) {
    case PixelFormat::R8Unorm:
        out = {1, Component::Unorm8, false, false};
        return true;
    case PixelFormat::R16Unorm:
        out = {1, Component::Unorm16, false, false};
        return true;
    case PixelFormat::RGBA8Unorm:
        out = {RgbaChannels, Component::Unorm8, false, false};
        return true;
    case PixelFormat::RGBA8UnormSrgb:
        out = {RgbaChannels, Component::Unorm8, false, true};
        return true;
    case PixelFormat::BGRA8Unorm:
        out = {RgbaChannels, Component::Unorm8, true, false};
        return true;
    case PixelFormat::BGRA8UnormSrgb:
        out = {RgbaChannels, Component::Unorm8, true, true};
        return true;
    case PixelFormat::R16Float:
        out = {1, Component::Half, false, false};
        return true;
    case PixelFormat::RGBA16Float:
        out = {RgbaChannels, Component::Half, false, false};
        return true;
    case PixelFormat::R32Float:
        out = {1, Component::Float, false, false};
        return true;
    case PixelFormat::RGBA32Float:
        out = {RgbaChannels, Component::Float, false, false};
        return true;
    default:
        return false;
    }
}

bool BlockLayoutOf(PixelFormat format, BlockLayout& out) noexcept {
    switch (format) {
    case PixelFormat::BC1Unorm:
        out = {TextureBlockFormat::Bc1, false};
        return true;
    case PixelFormat::BC1UnormSrgb:
        out = {TextureBlockFormat::Bc1, true};
        return true;
    case PixelFormat::BC3Unorm:
        out = {TextureBlockFormat::Bc3, false};
        return true;
    case PixelFormat::BC3UnormSrgb:
        out = {TextureBlockFormat::Bc3, true};
        return true;
    case PixelFormat::BC4Unorm:
        out = {TextureBlockFormat::Bc4, false};
        return true;
    case PixelFormat::BC5Unorm:
        out = {TextureBlockFormat::Bc5, false};
        return true;
    case PixelFormat::BC6HUfloat:
        out = {TextureBlockFormat::Bc6h, false};
        return true;
    case PixelFormat::BC7Unorm:
        out = {TextureBlockFormat::Bc7, false};
        return true;
    case PixelFormat::BC7UnormSrgb:
        out = {TextureBlockFormat::Bc7, true};
        return true;
    case PixelFormat::EACR11Unorm:
        out = {TextureBlockFormat::EacR11, false};
        return true;
    case PixelFormat::ASTC4x4Unorm:
        out = {TextureBlockFormat::Astc4x4, false};
        return true;
    case PixelFormat::ASTC4x4UnormSrgb:
        out = {TextureBlockFormat::Astc4x4, true};
        return true;
    case PixelFormat::ASTC6x6Unorm:
        out = {TextureBlockFormat::Astc6x6, false};
        return true;
    case PixelFormat::ASTC6x6UnormSrgb:
        out = {TextureBlockFormat::Astc6x6, true};
        return true;
    case PixelFormat::ASTC8x8Unorm:
        out = {TextureBlockFormat::Astc8x8, false};
        return true;
    case PixelFormat::ASTC8x8UnormSrgb:
        out = {TextureBlockFormat::Astc8x8, true};
        return true;
    case PixelFormat::ASTC10x10Unorm:
        out = {TextureBlockFormat::Astc10x10, false};
        return true;
    case PixelFormat::ASTC10x10UnormSrgb:
        out = {TextureBlockFormat::Astc10x10, true};
        return true;
    case PixelFormat::ASTC12x12Unorm:
        out = {TextureBlockFormat::Astc12x12, false};
        return true;
    case PixelFormat::ASTC12x12UnormSrgb:
        out = {TextureBlockFormat::Astc12x12, true};
        return true;
    default:
        return false;
    }
}

uint32 ComponentBytes(Component component) noexcept {
    switch (component) {
    case Component::Unorm8:
        return sizeof(uint8);
    case Component::Unorm16:
    case Component::Half:
        return sizeof(uint16);
    case Component::Float:
        return sizeof(float);
    }

    return 0;
}

// 원본 형식의 성분이다. Invalid는 부르는 쪽이 거른다.
Component SourceComponent(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G16:
    case TextureSourceFormat::GA16:
    case TextureSourceFormat::RGBA16:
        return Component::Unorm16;
    case TextureSourceFormat::RGBA16F:
    case TextureSourceFormat::R16F:
        return Component::Half;
    case TextureSourceFormat::RGBA32F:
    case TextureSourceFormat::R32F:
        return Component::Float;
    case TextureSourceFormat::Invalid:
    case TextureSourceFormat::G8:
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::RGBA8:
        break;
    }

    return Component::Unorm8;
}

float ReadComponent(const uint8* in, Component component) noexcept {
    switch (component) {
    case Component::Unorm8:
        return static_cast<float>(in[0]) / Unorm8Max;
    case Component::Unorm16: {
        uint16 value = 0;
        memcpy(&value, in, sizeof(value));
        return static_cast<float>(value) / Unorm16Max;
    }

    case Component::Half: {
        uint16 bits = 0;
        memcpy(&bits, in, sizeof(bits));
        return Float16::FromBits(bits).ToFloat();
    }

    case Component::Float: {
        float value = 0.0f;
        memcpy(&value, in, sizeof(value));
        return value;
    }
    }

    return 0.0f;
}

// 단일 채널은 (R, 0, 0, 1)이다(GPU 표본과 같다).
void DecodePlain(const PlainLayout& layout, Span<const uint8> bytes,
                 Array<LinearColor>& out) noexcept {
    const uint32 component = ComponentBytes(layout.component);
    const uint32 texelBytes = component * layout.channels;
    for (usize index = 0; index < out.Size(); ++index) {
        const uint8* texel = bytes.Data() + index * texelBytes;
        LinearColor& value = out[index];
        if (layout.channels == 1) {
            value = LinearColor(ReadComponent(texel, layout.component), 0.0f, 0.0f, 1.0f);
            continue;
        }

        float channels[RgbaChannels] = {};
        for (uint32 channel = 0; channel < RgbaChannels; ++channel) {
            channels[channel] = ReadComponent(texel + channel * component, layout.component);
        }

        value = layout.bgra ? LinearColor(channels[2], channels[1], channels[0], channels[3])
                            : LinearColor(channels[0], channels[1], channels[2], channels[3]);
    }
}

// texel (x, y, slice)의 출력 번호다.
usize TexelIndex(uint32 sizeX, uint32 sizeY, uint32 slice, uint32 x, uint32 y) noexcept {
    return (static_cast<usize>(slice) * sizeY + y) * sizeX + x;
}

// BC·EAC 블록 형식을 푼다(블록 4 × 4 — 가장자리 블록은 그림 안 texel만 쓴다).
void DecodeBlocks(TextureBlockFormat format, Span<const uint8> bytes, uint32 sizeX, uint32 sizeY,
                  uint32 slices, Array<LinearColor>& out) noexcept {
    const uint32 blockBytes = TextureBlockBytes(format);
    const uint32 columns = (sizeX + TextureBlockSize - 1) / TextureBlockSize;
    const uint32 rows = (sizeY + TextureBlockSize - 1) / TextureBlockSize;
    usize offset = 0;
    for (uint32 slice = 0; slice < slices; ++slice) {
        for (uint32 row = 0; row < rows; ++row) {
            for (uint32 column = 0; column < columns; ++column) {
                const uint8* block = bytes.Data() + offset;
                offset += blockBytes;
                LinearColor texels[TextureBlockTexels];
                if (format == TextureBlockFormat::Bc6h) {
                    uint16 halfs[TextureBlockTexels * RgbaChannels] = {};
                    DecodeTextureBlockHalf(block, halfs);
                    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
                        const uint16* h = halfs + texel * RgbaChannels;
                        texels[texel] = LinearColor(
                            Float16::FromBits(h[0]).ToFloat(), Float16::FromBits(h[1]).ToFloat(),
                            Float16::FromBits(h[2]).ToFloat(), Float16::FromBits(h[3]).ToFloat());
                    }
                } else if (format == TextureBlockFormat::EacR11) {
                    uint16 values[TextureBlockTexels] = {};
                    DecodeEacR11Block(block, values);
                    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
                        texels[texel] = LinearColor(static_cast<float>(values[texel]) / EacR11Max,
                                                    0.0f, 0.0f, 1.0f);
                    }
                } else {
                    uint8 rgba[TextureBlockRgbaBytes] = {};
                    DecodeTextureBlock(format, block, rgba);
                    for (uint32 texel = 0; texel < TextureBlockTexels; ++texel) {
                        const uint8* c = rgba + texel * TextureBlockTexelBytes;
                        texels[texel] = LinearColor(c[0] / Unorm8Max, c[1] / Unorm8Max,
                                                    c[2] / Unorm8Max, c[3] / Unorm8Max);
                    }
                }

                for (uint32 y = 0; y < TextureBlockSize; ++y) {
                    for (uint32 x = 0; x < TextureBlockSize; ++x) {
                        const uint32 px = column * TextureBlockSize + x;
                        const uint32 py = row * TextureBlockSize + y;
                        if (px < sizeX && py < sizeY) {
                            out[TexelIndex(sizeX, sizeY, slice, px, py)] =
                                texels[y * TextureBlockSize + x];
                        }
                    }
                }
            }
        }
    }
}

float SwizzleChannel(const LinearColor& value, TextureSwizzle swizzle) noexcept {
    switch (swizzle) {
    case TextureSwizzle::R:
        return value.r;
    case TextureSwizzle::G:
        return value.g;
    case TextureSwizzle::B:
        return value.b;
    case TextureSwizzle::A:
        return value.a;
    case TextureSwizzle::Zero:
        return 0.0f;
    case TextureSwizzle::One:
        return 1.0f;
    }

    return 0.0f;
}

bool IsIdentitySwizzle(const TexturePlatformData& data) noexcept {
    return data.swizzleR == TextureSwizzle::R && data.swizzleG == TextureSwizzle::G &&
           data.swizzleB == TextureSwizzle::B && data.swizzleA == TextureSwizzle::A;
}

// srgb면 저장된 RGB를 선형으로 바꾸고, 그 뒤 스위즐을 적용한다(GPU 표본 순서 — sRGB 디코드는
// 저장 채널에 걸리고 view 스위즐은 그 결과를 섞는다).
void Finish(const TexturePlatformData& data, bool srgb, Array<LinearColor>& out) noexcept {
    const bool swizzle = !IsIdentitySwizzle(data);
    for (LinearColor& value : out) {
        if (srgb) {
            value = LinearColor(static_cast<float>(deterministic::SrgbToLinear(value.r)),
                                static_cast<float>(deterministic::SrgbToLinear(value.g)),
                                static_cast<float>(deterministic::SrgbToLinear(value.b)), value.a);
        }

        if (swizzle) {
            value = LinearColor(
                SwizzleChannel(value, data.swizzleR), SwizzleChannel(value, data.swizzleG),
                SwizzleChannel(value, data.swizzleB), SwizzleChannel(value, data.swizzleA));
        }
    }
}

} // namespace

} // namespace texture_linear_decode

TextureSourceGamma TextureSourceGammaOf(const Texture& texture) noexcept {
    const TextureSourceFormat format = texture.source.format;
    const bool eightBit = format == TextureSourceFormat::G8 || format == TextureSourceFormat::GA8 ||
                          format == TextureSourceFormat::RGBA8;
    if (!eightBit || texture.srgb == 0) {
        return TextureSourceGamma::Linear;
    }

    return texture.useLegacyGamma != 0 ? TextureSourceGamma::Pow22 : TextureSourceGamma::Srgb;
}

Result<void> DecodeTextureSourceLinear(Allocator& allocator, const TextureSource& source,
                                       TextureSourceGamma gamma, Span<const uint8> bulk,
                                       Array<LinearColor>& out) noexcept {
    if (source.format == TextureSourceFormat::Invalid || source.sizeX == 0 || source.sizeY == 0 ||
        source.numSlices == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 mipBytes =
        TextureSourceBytes(source.format, source.sizeX, source.sizeY, source.numSlices, 1, false);
    if (mipBytes == 0 || bulk.Size() < mipBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    TextureSourceImage image;
    image.format = source.format;
    image.gamma = gamma;
    image.sizeX = source.sizeX;
    image.sizeY = source.sizeY;
    image.numSlices = source.numSlices;
    image.bytes = bulk.Left(static_cast<usize>(mipBytes));
    Array<uint8> floats(allocator);
    if (auto converted =
            ConvertTextureSource(allocator, image, TextureSourceFormat::RGBA32F,
                                 TextureSourceGamma::Linear, source.sizeX, source.sizeY, floats);
        !converted) {
        return converted;
    }

    const usize count = static_cast<usize>(source.sizeX) * source.sizeY * source.numSlices;
    if (floats.Size() != count * sizeof(LinearColor)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.Clear();
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    memcpy(out.Data(), floats.Data(), floats.Size());
    return Result<void>::Success();
}

Result<void> DecodeTextureSourceChannel(const TextureSource& source, Span<const uint8> bulk,
                                        Array<float>& out) noexcept {
    if (source.format == TextureSourceFormat::Invalid || source.sizeX == 0 || source.sizeY == 0 ||
        source.numSlices == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 mipBytes =
        TextureSourceBytes(source.format, source.sizeX, source.sizeY, source.numSlices, 1, false);
    if (mipBytes == 0 || bulk.Size() < mipBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 texelBytes = TextureSourceTexelBytes(source.format);
    const auto component = texture_linear_decode::SourceComponent(source.format);
    out.Clear();
    if (auto resized = out.TryResize(static_cast<usize>(mipBytes / texelBytes)); !resized) {
        return resized;
    }

    const uint8* texel = bulk.Data();
    for (float& value : out) {
        value = texture_linear_decode::ReadComponent(texel, component);
        texel += texelBytes;
    }

    return Result<void>::Success();
}

Result<void> DecodeTexturePlatformMip(Allocator& allocator, const TexturePlatformData& data,
                                      uint32 mip, Span<const uint8> bytes,
                                      Array<LinearColor>& out) noexcept {
    if (mip >= data.mips.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TextureMipData& level = data.mips[mip];
    const uint32 sizeX = level.sizeX;
    const uint32 sizeY = level.sizeY;
    const uint32 slices = data.dimension == TextureDimension::Volume ? level.sizeZ : data.numSlices;
    if (sizeX == 0 || sizeY == 0 || slices == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto format = graphics::PixelFormatFromNumber(data.pixelFormat);
    if (!format) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize count = static_cast<usize>(sizeX) * sizeY * slices;
    texture_linear_decode::PlainLayout plain;
    texture_linear_decode::BlockLayout block;
    bool srgb = data.srgb;
    if (texture_linear_decode::PlainLayoutOf(format.Value(), plain)) {
        const uint64 expected = static_cast<uint64>(count) *
                                texture_linear_decode::ComponentBytes(plain.component) *
                                plain.channels;
        if (bytes.Size() != expected) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        out.Clear();
        if (auto resized = out.TryResize(count); !resized) {
            return resized;
        }

        texture_linear_decode::DecodePlain(plain, bytes, out);
        srgb = srgb || plain.srgb;
    } else if (texture_linear_decode::BlockLayoutOf(format.Value(), block)) {
        auto expected = TextureBlockOutputBytes(block.format, sizeX, sizeY, slices);
        if (!expected) {
            return Result<void>::Failure(expected.Error());
        }

        if (bytes.Size() != expected.Value()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        out.Clear();
        if (auto resized = out.TryResize(count); !resized) {
            return resized;
        }

        if (TextureBlockIsAstc(block.format)) {
            Array<uint8> rgba(allocator);
            if (auto resized = rgba.TryResize(count * TextureBlockTexelBytes); !resized) {
                return resized;
            }

            if (auto decoded = DecodeAstcBlocks(block.format, bytes, sizeX, sizeY, slices,
                                                block.srgb, rgba.View());
                !decoded) {
                return decoded;
            }

            for (usize index = 0; index < count; ++index) {
                const uint8* c = rgba.Data() + index * TextureBlockTexelBytes;
                out[index] = LinearColor(c[0] / texture_linear_decode::Unorm8Max,
                                         c[1] / texture_linear_decode::Unorm8Max,
                                         c[2] / texture_linear_decode::Unorm8Max,
                                         c[3] / texture_linear_decode::Unorm8Max);
            }
        } else {
            texture_linear_decode::DecodeBlocks(block.format, bytes, sizeX, sizeY, slices, out);
        }

        srgb = srgb || block.srgb;
    } else {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    texture_linear_decode::Finish(data, srgb, out);
    return Result<void>::Success();
}

} // namespace rocks
