// 지형의 값과 render target의 픽셀 시험이다(Docs/Design/Terrain 17.8절): 형식마다의 왕복, 반올림,
// 범위를 벗어난 값, 수가 아닌 값, 거절하는 형식과 크기.
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Float16.h>
#include <Core/Math/IntVector.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/TerrainTargetFormats.h>

#include "../Private/RenderTargets/TerrainTargetImage.h"
#include "../Private/RenderTargets/TerrainTargetPixels.h"

namespace rocks::test::terrain_editor::target_pixels_tests_file {

namespace {

using graphics::PixelFormat;

constexpr TerrainFileSize AllHeights{.width = 256, .height = 256};
constexpr TerrainFileSize AllWeights{.width = 16, .height = 16};
// 이 값까지는 16 bit float이 모든 정수를 담는다.
constexpr uint16 LastExactHalf = 2048;

constexpr PixelFormat WeightFormats[] = {PixelFormat::R8Unorm,     PixelFormat::R16Float,
                                         PixelFormat::R32Float,    PixelFormat::RGBA8Unorm,
                                         PixelFormat::RGBA16Float, PixelFormat::RGBA32Float};

struct HeightLayout {
    PixelFormat format;
    TerrainHeightChannels channels;
};

template <class TSample>
TerrainSampleImage<TSample> Counting(const TerrainFileSize& size) noexcept {
    TerrainSampleImage<TSample> image;
    image.size = size;
    CHECK(image.values.TryResize(size.Count()));
    for (usize index = 0; index < image.values.Size(); ++index) {
        image.values[index] = static_cast<TSample>(index);
    }

    return image;
}

template <class TSample>
bool IsSame(const TerrainSampleImage<TSample>& left,
            const TerrainSampleImage<TSample>& right) noexcept {
    if (!(left.size == right.size) || left.values.Size() != right.values.Size()) {
        return false;
    }

    for (usize index = 0; index < left.values.Size(); ++index) {
        if (left.values[index] != right.values[index]) {
            return false;
        }
    }

    return true;
}

Span<const uint8> BytesOf(Span<const float> texels) noexcept {
    return {reinterpret_cast<const uint8*>(texels.Data()), texels.Size() * sizeof(float)};
}

TerrainTargetImage RowOf(PixelFormat format, int32 width, Span<const float> texels) noexcept {
    return {.format = format, .size = {.width = width, .height = 1}, .bytes = BytesOf(texels)};
}

} // namespace

// 담는 방법마다 65536개의 높이가 모두 그대로 돌아온다.
TEST(TerrainTargetPixels_KeepsEveryHeight) {
    const TerrainHeightImage heights = Counting<uint16>(AllHeights);
    const HeightLayout layouts[] = {{PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen},
                                    {PixelFormat::RGBA16Float, TerrainHeightChannels::RedGreen},
                                    {PixelFormat::RGBA32Float, TerrainHeightChannels::RedGreen},
                                    {PixelFormat::RGBA32Float, TerrainHeightChannels::Red},
                                    {PixelFormat::R32Float, TerrainHeightChannels::RedGreen},
                                    {PixelFormat::R32Float, TerrainHeightChannels::Red}};
    for (const HeightLayout& layout : layouts) {
        CHECK(CanHoldTerrainHeights(layout.format, layout.channels));
        CHECK(!RoundsTerrainHeights(layout.format, layout.channels));
        Array<uint8> bytes(TerrainAllocator());
        REQUIRE(EncodeTerrainHeights(heights, layout.format, layout.channels, bytes));
        TerrainHeightImage back;
        const auto reading = DecodeTerrainHeights({layout.format, AllHeights, bytes.View()},
                                                  AllHeights, layout.channels, back);
        REQUIRE(reading);
        CHECK(reading.Value().clamped == 0 && !reading.Value().invalid);
        CHECK(IsSame(heights, back));
    }
}

// 16 bit float의 R 하나는 2048까지 그대로이고, 그 위는 가장 가까운 값이다.
TEST(TerrainTargetPixels_RoundsHalfHeights) {
    const TerrainHeightImage heights = Counting<uint16>(AllHeights);
    CHECK(RoundsTerrainHeights(PixelFormat::RGBA16Float, TerrainHeightChannels::Red));
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(
        EncodeTerrainHeights(heights, PixelFormat::RGBA16Float, TerrainHeightChannels::Red, bytes));
    TerrainHeightImage back;
    const auto reading = DecodeTerrainHeights({PixelFormat::RGBA16Float, AllHeights, bytes.View()},
                                              AllHeights, TerrainHeightChannels::Red, back);
    REQUIRE(reading);
    CHECK(reading.Value().clamped == 0 && !reading.Value().invalid);
    REQUIRE(back.size == AllHeights);
    bool isRight = true;
    for (usize index = 0; index < back.values.Size(); ++index) {
        const uint16 expected =
            index <= LastExactHalf
                ? static_cast<uint16>(index)
                : static_cast<uint16>(
                      Float16::FromFloatClamped(static_cast<float>(index)).ToFloat());
        isRight = isRight && back.values[index] == expected;
    }

    CHECK(isRight);
    // 무한대가 되지 않는다.
    CHECK(back.values.Last() == static_cast<uint16>(Float16::MaxFinite));
}

TEST(TerrainTargetPixels_KeepsEveryWeight) {
    const TerrainWeightImage weights = Counting<uint8>(AllWeights);
    for (const PixelFormat format : WeightFormats) {
        CHECK(CanExportTerrainWeights(format) && CanImportTerrainWeights(format));
        Array<uint8> bytes(TerrainAllocator());
        REQUIRE(EncodeTerrainWeights(weights, format, bytes));
        TerrainWeightImage back;
        const auto reading =
            DecodeTerrainWeights({format, AllWeights, bytes.View()}, AllWeights, back);
        REQUIRE(reading);
        CHECK(reading.Value().clamped == 0 && !reading.Value().invalid);
        CHECK(IsSame(weights, back));
    }
}

// 위 8 bit가 R, 아래 8 bit가 G다. 쓰지 않는 채널은 B가 0, 알파가 1이다.
TEST(TerrainTargetPixels_PlacesChannels) {
    TerrainHeightImage height;
    height.size = {.width = 1, .height = 1};
    REQUIRE(height.values.TryPushBack(uint16{0x12ab}));
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(EncodeTerrainHeights(height, PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen,
                                 bytes));
    REQUIRE(bytes.Size() == 4);
    CHECK(bytes[0] == 0x12 && bytes[1] == 0xab && bytes[2] == 0 && bytes[3] == 0xff);

    TerrainWeightImage weight;
    weight.size = {.width = 1, .height = 1};
    REQUIRE(weight.values.TryPushBack(uint8{77}));
    REQUIRE(EncodeTerrainWeights(weight, PixelFormat::RGBA8Unorm, bytes));
    REQUIRE(bytes.Size() == 4);
    CHECK(bytes[0] == 77 && bytes[1] == 0 && bytes[2] == 0 && bytes[3] == 0xff);
}

// 셰이더가 계산한 값은 정수보다 조금 작을 수 있다. 버리지 않고 반올림한다.
TEST(TerrainTargetPixels_RoundsAndClamps) {
    const float whole[] = {99.6f, 100.4f, -0.4f, 65535.4f, -3.0f, 70000.0f};
    TerrainHeightImage heights;
    auto reading =
        DecodeTerrainHeights(RowOf(PixelFormat::R32Float, 6, whole), {.width = 6, .height = 1},
                             TerrainHeightChannels::Red, heights);
    REQUIRE(reading && heights.values.Size() == 6);
    CHECK(heights.values[0] == 100 && heights.values[1] == 100 && heights.values[2] == 0);
    CHECK(heights.values[3] == 65535 && heights.values[4] == 0 && heights.values[5] == 65535);
    CHECK(reading.Value().clamped == 2);

    // 텍셀 하나에서 두 채널이 벗어나도 하나로 센다. B와 알파는 보지 않는다.
    const float split[] = {1.5f, -2.0f, 9.0f, -9.0f, 0.0f, 1.0f, 5.0f, 5.0f};
    reading =
        DecodeTerrainHeights(RowOf(PixelFormat::RGBA32Float, 2, split), {.width = 2, .height = 1},
                             TerrainHeightChannels::RedGreen, heights);
    REQUIRE(reading && heights.values.Size() == 2);
    CHECK(heights.values[0] == 0xff00 && heights.values[1] == 0x00ff);
    CHECK(reading.Value().clamped == 1);

    const float painted[] = {0.5f, 1.25f, -0.25f};
    TerrainWeightImage weights;
    reading = DecodeTerrainWeights(RowOf(PixelFormat::R32Float, 3, painted),
                                   {.width = 3, .height = 1}, weights);
    REQUIRE(reading && weights.values.Size() == 3);
    CHECK(weights.values[0] == 128 && weights.values[1] == 255 && weights.values[2] == 0);
    CHECK(reading.Value().clamped == 2);
}

TEST(TerrainTargetPixels_FindsFirstInvalidValue) {
    const float bad[] = {platform::PlatformMath::QuietNaN<float>(),
                         platform::PlatformMath::Infinity<float>(),
                         -platform::PlatformMath::Infinity<float>()};
    for (const float value : bad) {
        // 2 × 2에서 (1, 0)과 (0, 1)이 수가 아니다.
        const float texels[] = {1.0f, value, value, 4.0f};
        const TerrainTargetImage source{.format = PixelFormat::R32Float,
                                        .size = {.width = 2, .height = 2},
                                        .bytes = BytesOf(texels)};
        TerrainHeightImage heights;
        auto reading =
            DecodeTerrainHeights(source, source.size, TerrainHeightChannels::Red, heights);
        REQUIRE(reading && reading.Value().invalid);
        CHECK(*reading.Value().invalid == IntVec2(1, 0) && heights.values.IsEmpty());
        TerrainWeightImage weights;
        reading = DecodeTerrainWeights(source, source.size, weights);
        REQUIRE(reading && reading.Value().invalid);
        CHECK(*reading.Value().invalid == IntVec2(1, 0) && weights.values.IsEmpty());

        // 읽지 않는 텍셀과 채널은 상관없다.
        reading = DecodeTerrainHeights(source, {.width = 1, .height = 1},
                                       TerrainHeightChannels::Red, heights);
        CHECK(reading && !reading.Value().invalid && heights.values.Size() == 1);
        const float unused[] = {0.0f, 0.0f, value, value};
        reading = DecodeTerrainHeights(RowOf(PixelFormat::RGBA32Float, 1, unused),
                                       {.width = 1, .height = 1}, TerrainHeightChannels::RedGreen,
                                       heights);
        CHECK(reading && !reading.Value().invalid);
        const float green[] = {0.0f, value, 0.0f, 1.0f};
        reading = DecodeTerrainHeights(RowOf(PixelFormat::RGBA32Float, 1, green),
                                       {.width = 1, .height = 1}, TerrainHeightChannels::RedGreen,
                                       heights);
        CHECK(reading && reading.Value().invalid);
    }
}

// 큰 그림의 왼쪽 위만 읽는다. 행의 간격은 그림의 것이다.
TEST(TerrainTargetPixels_ReadsCorner) {
    const TerrainHeightImage heights = Counting<uint16>({.width = 5, .height = 3});
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(EncodeTerrainHeights(heights, PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen,
                                 bytes));
    TerrainHeightImage corner;
    REQUIRE(DecodeTerrainHeights({PixelFormat::RGBA8Unorm, heights.size, bytes.View()},
                                 {.width = 2, .height = 3}, TerrainHeightChannels::RedGreen,
                                 corner));
    const uint16 expected[] = {0, 1, 5, 6, 10, 11};
    REQUIRE(corner.values.Size() == 6);
    for (usize index = 0; index < corner.values.Size(); ++index) {
        CHECK(corner.values[index] == expected[index]);
    }
}

TEST(TerrainTargetPixels_RefusesFormatsAndSizes) {
    CHECK(!CanHoldTerrainHeights(PixelFormat::RGBA8Unorm, TerrainHeightChannels::Red));
    for (const PixelFormat format :
         {PixelFormat::R8Unorm, PixelFormat::RG8Unorm, PixelFormat::RGBA8UnormSrgb,
          PixelFormat::R16Float, PixelFormat::RG16Float, PixelFormat::RG32Float,
          PixelFormat::RGB10A2Unorm, PixelFormat::R32Sint, PixelFormat::R32Uint}) {
        CHECK(!CanHoldTerrainHeights(format, TerrainHeightChannels::RedGreen));
        CHECK(!CanHoldTerrainHeights(format, TerrainHeightChannels::Red));
    }

    // 가져오기는 정수가 아니면 된다.
    CHECK(CanImportTerrainWeights(PixelFormat::RG8Unorm) &&
          CanImportTerrainWeights(PixelFormat::RGBA8UnormSrgb) &&
          CanImportTerrainWeights(PixelFormat::RGB10A2Unorm) &&
          !CanExportTerrainWeights(PixelFormat::RG8Unorm) &&
          !CanExportTerrainWeights(PixelFormat::RGBA8UnormSrgb));
    CHECK(!CanImportTerrainWeights(PixelFormat::R32Sint) &&
          !CanImportTerrainWeights(PixelFormat::R32Uint));

    const TerrainHeightImage heights = Counting<uint16>({.width = 2, .height = 2});
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(bytes.TryPushBack(uint8{1}));
    CHECK(EncodeTerrainHeights(heights, PixelFormat::RGBA8Unorm, TerrainHeightChannels::Red, bytes)
              .Error() == ErrorCode::Unsupported);
    CHECK(bytes.IsEmpty());
    const TerrainWeightImage weights = Counting<uint8>({.width = 2, .height = 2});
    CHECK(EncodeTerrainWeights(weights, PixelFormat::R32Uint, bytes).Error() ==
          ErrorCode::Unsupported);
    TerrainHeightImage broken = Counting<uint16>({.width = 2, .height = 2});
    broken.size.width = 3;
    CHECK(EncodeTerrainHeights(broken, PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen,
                               bytes)
              .Error() == ErrorCode::InvalidArgument);

    REQUIRE(EncodeTerrainHeights(heights, PixelFormat::RGBA8Unorm, TerrainHeightChannels::RedGreen,
                                 bytes));
    TerrainHeightImage back;
    // byte의 수가 다르거나, 그림보다 크게 읽는다.
    CHECK(DecodeTerrainHeights({PixelFormat::RGBA8Unorm, heights.size, bytes.View().LeftChop(4)},
                               heights.size, TerrainHeightChannels::RedGreen, back)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(DecodeTerrainHeights({PixelFormat::RGBA8Unorm, heights.size, bytes.View()},
                               {.width = 3, .height = 2}, TerrainHeightChannels::RedGreen, back)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(DecodeTerrainHeights({PixelFormat::RGBA8Unorm, heights.size, bytes.View()}, {},
                               TerrainHeightChannels::RedGreen, back)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(DecodeTerrainHeights({PixelFormat::RGBA8Unorm, heights.size, bytes.View()}, heights.size,
                               TerrainHeightChannels::Red, back)
              .Error() == ErrorCode::Unsupported);
    TerrainWeightImage painted;
    CHECK(DecodeTerrainWeights({PixelFormat::R32Uint, heights.size, bytes.View()}, heights.size,
                               painted)
              .Error() == ErrorCode::Unsupported);
}

} // namespace rocks::test::terrain_editor::target_pixels_tests_file
