// 텍스처 원본을 붓 그림으로 푸는 시험이다(Docs/Design/Terrain 8.9.4절 — 에디터 데이터 빌드):
// 형식마다의 channel, sRGB, 부동소수의 자르기, 몇 줄씩 풀기, 거부.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TestSupport/Test.h>
#include <Texture/TextureSource.h>

#include "../Private/Tools/TerrainBrushImageDecode.h"

namespace rocks::test::terrain_editor::brush_image_decode_tests_file {

namespace {

TextureSource DecodeSource(TextureSourceFormat format, uint32 sizeX, uint32 sizeY) noexcept {
    TextureSource source;
    source.format = format;
    source.sizeX = sizeX;
    source.sizeY = sizeY;
    source.numSlices = 1;
    return source;
}

// channel을 읽은 값이 expected와 같은지다.
bool DecodesTo(const TextureSource& source, Span<const uint8> bulk, TerrainImageChannel channel,
               Span<const uint8> expected,
               TextureSourceGamma gamma = TextureSourceGamma::Linear) noexcept {
    auto image = DecodeTerrainBrushImage(source, gamma, bulk, channel);
    if (!image || image.Value()->Values().Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (image.Value()->Values()[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

template <usize Count>
Span<const uint8> DecodeBytes(const float (&values)[Count]) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values), sizeof(values));
}

} // namespace

TEST(TerrainBrushImage_DecodeChannels) {
    const uint8 colors[] = {10, 20, 30, 40, 50, 60, 70, 80, 15, 25, 35, 45, 55, 65, 75, 85};
    const TextureSource color = DecodeSource(TextureSourceFormat::RGBA8, 2, 2);
    CHECK(DecodesTo(color, colors, TerrainImageChannel::Red, {{10, 50, 15, 55}}));
    CHECK(DecodesTo(color, colors, TerrainImageChannel::Green, {{20, 60, 25, 65}}));
    CHECK(DecodesTo(color, colors, TerrainImageChannel::Blue, {{30, 70, 35, 75}}));
    CHECK(DecodesTo(color, colors, TerrainImageChannel::Alpha, {{40, 80, 45, 85}}));

    // 형식에 없는 channel은 Red다.
    const uint8 grays[] = {0, 100, 255, 7};
    const TextureSource gray = DecodeSource(TextureSourceFormat::G8, 2, 2);
    for (const TerrainImageChannel channel :
         {TerrainImageChannel::Red, TerrainImageChannel::Green, TerrainImageChannel::Blue,
          TerrainImageChannel::Alpha}) {
        CHECK(DecodesTo(gray, grays, channel, grays));
    }

    const uint8 pairs[] = {11, 22, 33, 44, 55, 66, 77, 88};
    const TextureSource pair = DecodeSource(TextureSourceFormat::GA8, 2, 2);
    CHECK(DecodesTo(pair, pairs, TerrainImageChannel::Red, {{11, 33, 55, 77}}));
    CHECK(DecodesTo(pair, pairs, TerrainImageChannel::Blue, {{11, 33, 55, 77}}));
    CHECK(DecodesTo(pair, pairs, TerrainImageChannel::Alpha, {{22, 44, 66, 88}}));
}

// 색은 선형으로 풀고 알파는 그대로다. 실수는 0과 1 사이로 자른다.
TEST(TerrainBrushImage_DecodeValues) {
    const uint8 half[] = {128, 255, 0, 128, 0, 0, 0, 0, 255, 0, 0, 255, 128, 0, 0, 1};
    const TextureSource color = DecodeSource(TextureSourceFormat::RGBA8, 2, 2);
    // ((128 / 255 + 0.055) / 1.055)^2.4 = 0.2159
    CHECK(DecodesTo(color, half, TerrainImageChannel::Red, {{55, 0, 255, 55}},
                    TextureSourceGamma::Srgb));
    CHECK(DecodesTo(color, half, TerrainImageChannel::Alpha, {{128, 0, 255, 1}},
                    TextureSourceGamma::Srgb));

    const float values[] = {-3.0f, 0.5f, 7.0f, platform::PlatformMath::QuietNaN<float>()};
    CHECK(DecodesTo(DecodeSource(TextureSourceFormat::R32F, 2, 2), DecodeBytes(values),
                    TerrainImageChannel::Red, {{0, 128, 255, 0}}));
}

// 한 번에 푸는 양보다 큰 그림도 줄이 밀리지 않는다. 뒤의 mip byte는 읽지 않는다.
TEST(TerrainBrushImage_DecodeStrips) {
    constexpr uint32 Width = 3000;
    constexpr uint32 Height = 701;
    SystemAllocator allocator;
    Array<uint8> bulk(allocator);
    REQUIRE(bulk.TryResize(usize{Width} * Height + 100));
    for (usize index = 0; index < usize{Width} * Height; ++index) {
        bulk[index] = static_cast<uint8>(index % 251);
    }

    CHECK(DecodesTo(DecodeSource(TextureSourceFormat::G8, Width, Height), bulk.View(),
                    TerrainImageChannel::Red, bulk.View().Left(usize{Width} * Height)));
}

TEST(TerrainBrushImage_DecodeRefusals) {
    const uint8 bytes[] = {1, 2, 3};
    const auto error = [&](const TextureSource& source) noexcept {
        return DecodeTerrainBrushImage(source, TextureSourceGamma::Linear, bytes,
                                       TerrainImageChannel::Red)
            .Error();
    };
    constexpr uint32 Most = TerrainBrushImage::MaxSide;
    CHECK(error(TextureSource{}) == ErrorCode::NotFound);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, 0, 3)) == ErrorCode::NotFound);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, Most + 1, 1)) == ErrorCode::CapacityExceeded);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, 1, Most + 1)) == ErrorCode::CapacityExceeded);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, 1, 3)) == ErrorCode::Unsupported);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, 3, 1)) == ErrorCode::Unsupported);
    CHECK(error(DecodeSource(TextureSourceFormat::G8, 2, 2)) == ErrorCode::CorruptData);
}

} // namespace rocks::test::terrain_editor::brush_image_decode_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
