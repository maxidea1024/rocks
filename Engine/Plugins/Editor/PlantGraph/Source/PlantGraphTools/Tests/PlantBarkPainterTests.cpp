// 나무껍질 시트를 그리는 시험이다(Docs/Design/Foliage 20.9절 "굽기").
#include "PlantBodyTestSupport.h"

#include <Base/InitializerList.h>
#include <PlantGraphTools/Surface/PlantBarkPainter.h>
#include <Task/WorkerScheduler.h>

#include <string.h>

namespace rocks::test::plant_bark_painter_file {

namespace {

using namespace plant_body;

constexpr uint32 Side = 512;

PlantBarkStrip StripOf(int32 around, int32 along) noexcept {
    PlantBarkStrip strip(TestAllocator());
    strip.tilesAround = around;
    strip.tilesAlong = along;
    return strip;
}

// 그림 하나를 시트 전체에 그린다.
template <class Texel>
Array<uint8> Painted(const PlantBarkFormat& format, const PlantBarkArea& area,
                     const PlantBarkStrip& strip, const PlantImageSize& size,
                     const Array<Texel>& image, WorkerScheduler* scheduler = nullptr) noexcept {
    PlantBarkPainter painter(TestAllocator());
    CHECK(painter.Begin(Side, format));
    CHECK(painter.Paint(area, strip, size, image.View(), scheduler, {}));
    return painter.Take();
}

uint16 WordAt(const Array<uint8>& bytes, usize index) noexcept {
    uint16 word = 0;
    memcpy(&word, bytes.Data() + index * sizeof(word), sizeof(word));
    return word;
}

// width × height에 f(x, y)를 적는다.
template <class Fill>
auto ImageOf(uint32 width, uint32 height, const Fill& fill) noexcept {
    Array<decltype(fill(0u, 0u))> image(TestAllocator());
    for (uint32 y = 0; y < height; ++y) {
        for (uint32 x = 0; x < width; ++x) {
            CHECK(image.TryPushBack(fill(x, y)));
        }
    }

    return image;
}

float Noise(uint32 x, uint32 y) noexcept {
    return static_cast<float>((x * 73 + y * 151 + x * y) % 97) / 96.0f;
}

constexpr PlantBarkArea WholeSheet{.left = 0, .right = Side, .innerLeft = 0, .innerRight = Side};

} // namespace

TEST(PlantBarkPainter_FormatsFollowTheChannel) {
    const PlantBarkFormat color = ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, false, false);
    CHECK(color.format == TextureSourceFormat::RGBA8 && color.isSrgb && !color.IsSingle());
    CHECK(ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, true, false).format ==
          TextureSourceFormat::RGBA16);
    CHECK(!ChoosePlantBarkFormat(PlantBarkChannel::Custom, false, false).isSrgb);
    CHECK(ChoosePlantBarkFormat(PlantBarkChannel::Custom, false, true).isSrgb);
    const auto custom = [](TextureCompressionSettings compression) noexcept {
        return ChoosePlantBarkFormat(PlantBarkChannel::Custom, false, true, compression);
    };
    CHECK(custom(TextureCompressionSettings::Masks).compression ==
          TextureCompressionSettings::Masks);
    CHECK(custom(TextureCompressionSettings::Normalmap).isNormal &&
          !custom(TextureCompressionSettings::Normalmap).isSrgb);
    const PlantBarkFormat height =
        ChoosePlantBarkFormat(PlantBarkChannel::Displacement, false, true);
    CHECK(height.format == TextureSourceFormat::G16 && !height.isSrgb && height.IsSingle());
    CHECK(height.compression == TextureCompressionSettings::Displacementmap);
    const PlantBarkFormat normal = ChoosePlantBarkFormat(PlantBarkChannel::Normal, true, true);
    CHECK(normal.isNormal && !normal.isSrgb && normal.format == TextureSourceFormat::RGBA8);
    CHECK(ChoosePlantBarkFormat(PlantBarkChannel::Roughness, true, true).format ==
          TextureSourceFormat::G8);
}

TEST(PlantBarkPainter_EmptyPlacesKeepTheDefault) {
    PlantBarkPainter painter(TestAllocator());
    REQUIRE(painter.Begin(Side, ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, false, false)));
    const PlantBarkArea area{.left = 10, .right = 20, .innerLeft = 12, .innerRight = 18};
    const auto red =
        ImageOf(4, 4, [](uint32, uint32) noexcept { return LinearColor(1.0f, 0.0f, 0.0f, 0.25f); });
    REQUIRE(painter.Paint(area, StripOf(1, 1), {4, 4}, red.View(), nullptr, {}));
    const Array<uint8> texels = painter.Take();
    REQUIRE(texels.Size() == static_cast<usize>(Side) * Side * 4);
    for (const uint32 row : {0u, Side / 2, Side - 1}) {
        const uint8* const line = texels.Data() + static_cast<usize>(row) * Side * 4;
        for (const uint32 x : {9u, 20u}) {
            CHECK(line[x * 4] == 128 && line[x * 4 + 2] == 128 && line[x * 4 + 3] == 255);
        }

        for (const uint32 x : {10u, 15u, 19u}) {
            CHECK(line[x * 4] == 255 && line[x * 4 + 1] == 0 && line[x * 4 + 3] == 64);
        }
    }

    REQUIRE(painter.Begin(Side, ChoosePlantBarkFormat(PlantBarkChannel::Cavity, false, false)));
    CHECK(painter.Take()[Side * 3 + 1] == 255);
}

TEST(PlantBarkPainter_SameSizeCopiesTheImage) {
    const auto image = ImageOf(Side, Side, [](uint32 x, uint32 y) noexcept { return Noise(x, y); });
    const Array<uint8> texels =
        Painted(ChoosePlantBarkFormat(PlantBarkChannel::Displacement, false, false), WholeSheet,
                StripOf(1, 1), {Side, Side}, image);
    bool isSame = true;
    for (usize at = 0; at < image.Size(); ++at) {
        isSame = isSame && WordAt(texels, at) == static_cast<uint16>(image[at] * 65535.0f + 0.5f);
    }

    CHECK(isSame);
}

TEST(PlantBarkPainter_ShrinkingAndGrowingKeepTheMean) {
    const PlantBarkFormat format =
        ChoosePlantBarkFormat(PlantBarkChannel::Displacement, false, false);
    for (const uint32 side : {3u, 64u, 700u, 1536u}) {
        const auto image =
            ImageOf(side, side, [](uint32 x, uint32 y) noexcept { return Noise(x, y); });
        double mean = 0.0;
        for (const float value : image) {
            mean += value;
        }

        const Array<uint8> texels = Painted(format, WholeSheet, StripOf(1, 1), {side, side}, image);
        double painted = 0.0;
        for (usize at = 0; at < static_cast<usize>(Side) * Side; ++at) {
            painted += WordAt(texels, at) / 65535.0;
        }

        mean /= static_cast<double>(image.Size());
        painted /= static_cast<double>(Side) * Side;
        CHECK(math::Abs(mean - painted) < 0.005);
    }

    // 픽셀마다 번갈아 바뀌는 그림을 여덟 배로 줄이면 고르다.
    const auto checker = ImageOf(
        Side * 8, 8, [](uint32 x, uint32 y) noexcept { return (x + y) % 2 == 0 ? 1.0f : 0.0f; });
    const Array<uint8> even = Painted(format, WholeSheet, StripOf(1, 1), {Side * 8, 8}, checker);
    bool isEven = true;
    for (usize at = 0; at < Side; ++at) {
        isEven = isEven && math::Abs(static_cast<int32>(WordAt(even, at)) - 32768) < 64;
    }

    CHECK(isEven);
}

// 여유의 픽셀은 한 바퀴 떨어진 안쪽의 픽셀과 같다. 그래서 이음매가 없다.
TEST(PlantBarkPainter_MarginsContinueTheRepeats) {
    const auto image = ImageOf(40, 24, [](uint32 x, uint32 y) noexcept { return Noise(x, y); });
    const PlantBarkArea area{.left = 100, .right = 260, .innerLeft = 120, .innerRight = 240};
    const Array<uint8> texels =
        Painted(ChoosePlantBarkFormat(PlantBarkChannel::Displacement, false, false), area,
                StripOf(3, 2), {40, 24}, image);
    bool isContinued = true;
    bool isRepeated = true;
    for (usize row = 0; row < Side / 2; ++row) {
        const usize line = row * Side;
        for (usize x = 100; x < 120; ++x) {
            isContinued = isContinued && WordAt(texels, line + x) == WordAt(texels, line + x + 120);
            isContinued = isContinued && WordAt(texels, line + 240 + x - 100) ==
                                             WordAt(texels, line + 120 + x - 100);
        }

        for (usize x = 120; x < 200; ++x) {
            isRepeated = isRepeated && math::Abs(static_cast<int32>(WordAt(texels, line + x)) -
                                                 WordAt(texels, line + x + 40)) <= 1;
            isRepeated = isRepeated && math::Abs(static_cast<int32>(WordAt(texels, line + x)) -
                                                 WordAt(texels, line + Side / 2 * Side + x)) <= 1;
        }
    }

    CHECK(isContinued && isRepeated);
}

TEST(PlantBarkPainter_ColorsAreFilteredInLinearLight) {
    // 흰색과 검은색이 반씩 섞이면 sRGB로 188이다.
    const auto image = ImageOf(Side * 4, 4, [](uint32 x, uint32) noexcept {
        const float value = x % 2 == 0 ? 1.0f : 0.0f;
        return LinearColor(value, value, value, 1.0f);
    });
    const Array<uint8> narrow =
        Painted(ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, false, false), WholeSheet,
                StripOf(1, 1), {Side * 4, 4}, image);
    CHECK(narrow[0] == 188 && narrow[Side * 2 + 1] == 188 && narrow[3] == 255);
    // 16비트는 선형으로 적는다.
    const Array<uint8> deep =
        Painted(ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, true, false), WholeSheet,
                StripOf(1, 1), {Side * 4, 4}, image);
    CHECK(math::Abs(static_cast<int32>(WordAt(deep, 0)) - 32768) <= 2);
    CHECK(WordAt(deep, 3) == 65535);
}

TEST(PlantBarkPainter_NormalsStayWhole) {
    // 45°씩 좌우로 기운 노멀이 섞이면 곧게 서고 길이가 1이다.
    constexpr float Lean = 0.70710678f;
    const auto image = ImageOf(Side * 4, 4, [](uint32 x, uint32) noexcept {
        return LinearColor((x % 2 == 0 ? Lean : -Lean) * 0.5f + 0.5f, 0.5f, Lean * 0.5f + 0.5f,
                           0.0f);
    });
    const Array<uint8> texels =
        Painted(ChoosePlantBarkFormat(PlantBarkChannel::Normal, false, false), WholeSheet,
                StripOf(1, 1), {Side * 4, 4}, image);
    CHECK(math::Abs(static_cast<int32>(texels[0]) - 128) <= 1 && texels[1] == 128);
    CHECK(texels[2] == 255 && texels[3] == 255);
}

TEST(PlantBarkPainter_ThreadsDoNotChangeThePicture) {
    WorkerScheduler scheduler(TestAllocator());
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    const auto image = ImageOf(333, 217, [](uint32 x, uint32 y) noexcept {
        return LinearColor(Noise(x, y), Noise(y, x), Noise(x + 1, y), Noise(x, y + 1));
    });
    const PlantBarkFormat format = ChoosePlantBarkFormat(PlantBarkChannel::BaseColor, false, false);
    const PlantBarkArea area{.left = 33, .right = 400, .innerLeft = 50, .innerRight = 383};
    const Array<uint8> alone = Painted(format, area, StripOf(2, 3), {333, 217}, image);
    const Array<uint8> shared = Painted(format, area, StripOf(2, 3), {333, 217}, image, &scheduler);
    REQUIRE(alone.Size() == shared.Size());
    CHECK(memcmp(alone.Data(), shared.Data(), alone.Size()) == 0);
}

TEST(PlantBarkPainter_RefusesWhatDoesNotFit) {
    PlantBarkPainter painter(TestAllocator());
    REQUIRE(painter.Begin(Side, ChoosePlantBarkFormat(PlantBarkChannel::Cavity, false, false)));
    const auto colors = ImageOf(2, 2, [](uint32, uint32) noexcept { return LinearColor(); });
    const auto values = ImageOf(2, 2, [](uint32, uint32) noexcept { return 0.5f; });
    const PlantBarkStrip strip = StripOf(1, 1);
    const auto refuses = [](const Result<void>& done) noexcept {
        return !done && done.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(refuses(painter.Paint(WholeSheet, strip, {2, 2}, colors.View(), nullptr, {})));
    CHECK(refuses(painter.Paint(WholeSheet, strip, {2, 3}, values.View(), nullptr, {})));
    PlantBarkArea wide = WholeSheet;
    wide.right = Side + 1;
    CHECK(refuses(painter.Paint(wide, strip, {2, 2}, values.View(), nullptr, {})));
    auto source = CancelSource::Create(TestAllocator());
    REQUIRE(source);
    source.Value().Cancel();
    const auto cancelled =
        painter.Paint(WholeSheet, strip, {2, 2}, values.View(), nullptr, source.Value().Token());
    CHECK(!cancelled && cancelled.Error() == ErrorCode::Cancelled);
}

} // namespace rocks::test::plant_bark_painter_file
