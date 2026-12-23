// 텍스처 원본에서 붓 그림 만들기(Docs/Design/Terrain 8.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushImageDecode.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks {

namespace {

// 한 번에 푸는 texel 수다(한 줄은 넘을 수 있다). RGBA32F라 이 수의 16배 byte가 든다.
constexpr uint32 BrushDecodeTexels = 1u << 20;
constexpr uint32 BrushDecodeMinSide = 2;
constexpr float BrushDecodeMax = 255.0f;

// format에 channel이 없으면 Red다(UE).
TerrainImageChannel BrushDecodeChannel(TextureSourceFormat format,
                                       TerrainImageChannel channel) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
    case TextureSourceFormat::G16:
    case TextureSourceFormat::R16F:
    case TextureSourceFormat::R32F:
        return TerrainImageChannel::Red;
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::GA16:
        return channel == TerrainImageChannel::Alpha ? channel : TerrainImageChannel::Red;
    default:
        return channel;
    }
}

float BrushDecodeValue(const LinearColor& color, TerrainImageChannel channel) noexcept {
    switch (channel) {
    case TerrainImageChannel::Green:
        return color.g;
    case TerrainImageChannel::Blue:
        return color.b;
    case TerrainImageChannel::Alpha:
        return color.a;
    case TerrainImageChannel::Red:
        break;
    }

    return color.r;
}

// 부동소수 원본에는 범위 밖 값과 NaN이 있을 수 있다.
uint8 BrushDecodeByte(float value) noexcept {
    return value > 0.0f ? static_cast<uint8>(math::Min(value, 1.0f) * BrushDecodeMax + 0.5f)
                        : uint8{0};
}

} // namespace

Result<SharedPtr<const TerrainBrushImage>>
DecodeTerrainBrushImage(const TextureSource& source, TextureSourceGamma gamma,
                        Span<const uint8> bulk, TerrainImageChannel channel) noexcept {
    using Made = Result<SharedPtr<const TerrainBrushImage>>;
    if (source.format == TextureSourceFormat::Invalid || source.sizeX == 0 || source.sizeY == 0) {
        return Made::Failure(ErrorCode::NotFound);
    }

    constexpr uint32 Most = TerrainBrushImage::MaxSide;
    if (source.sizeX > Most || source.sizeY > Most) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    // 한 줄뿐인 그림은 넓이가 없어 Alpha 붓이 아무 정점도 덮지 못한다.
    if (source.sizeX < BrushDecodeMinSide || source.sizeY < BrushDecodeMinSide) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    const usize rowBytes = usize{TextureSourceTexelBytes(source.format)} * source.sizeX;
    if (bulk.Size() < rowBytes * source.sizeY) {
        return Made::Failure(ErrorCode::CorruptData);
    }

    Allocator& allocator = TerrainAllocator();
    Array<uint8> values(allocator);
    if (auto sized = values.TryResize(usize{source.sizeX} * source.sizeY); !sized) {
        return Made::Failure(sized.Error());
    }

    const TerrainImageChannel read = BrushDecodeChannel(source.format, channel);
    const uint32 stripRows = math::Max(BrushDecodeTexels / source.sizeX, 1u);
    Array<LinearColor> texels(allocator);
    usize written = 0;
    for (uint32 row = 0; row < source.sizeY; row += stripRows) {
        TextureSource strip;
        strip.format = source.format;
        strip.sizeX = source.sizeX;
        strip.sizeY = math::Min(stripRows, source.sizeY - row);
        strip.numSlices = 1;
        const Span<const uint8> bytes(bulk.Data() + rowBytes * row, rowBytes * strip.sizeY);
        if (auto decoded = DecodeTextureSourceLinear(allocator, strip, gamma, bytes, texels);
            !decoded) {
            return Made::Failure(decoded.Error());
        }

        for (const LinearColor& texel : texels) {
            values[written] = BrushDecodeByte(BrushDecodeValue(texel, read));
            ++written;
        }
    }

    return TerrainBrushImage::Create(
        IntVec2(static_cast<int32>(source.sizeX), static_cast<int32>(source.sizeY)), Move(values));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
