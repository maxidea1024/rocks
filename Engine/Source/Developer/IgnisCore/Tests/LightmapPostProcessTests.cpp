// 라이트맵 후처리의 texel 계산 시험이다(Docs/Design/Ignis 14.15.3·14.15.4·14.15.8·14.15.10절):
// 누적 값 → texel 값, 튀는 texel 지우기, 빈 자리를 채울 texel 찾기, 테두리 채우기, 인코딩의 고정
// 결과.
#include "BakeSerialSplitter.h"

#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Lightmap/FindLightmapHoleSources.h>
#include <IgnisCore/Lightmap/LightmapEncode.h>
#include <IgnisCore/Lightmap/PadLightmapBorder.h>
#include <IgnisCore/Lightmap/RemoveLightmapFireflies.h>
#include <IgnisCore/Lightmap/ResolveLightmapTexel.h>
#include <TestSupport/Test.h>
#include <stdio.h>

namespace rocks::test::lightmap_post_process_tests_file {

using namespace rocks::ignis;

namespace {

constexpr uint32 Hq = LightmapHqCoefficientIndex;
constexpr uint32 Lq = LightmapLqCoefficientIndex;

bool Near(float actual, float expected) noexcept {
    constexpr float Tolerance = 1.0e-5f;
    return math::Abs(actual - expected) <= Tolerance * math::Max(1.0f, math::Abs(expected));
}

// 네 종류의 합이 서로 다른 누적 값이다.
BakeTexelAccumulator MakeAccumulator(uint32 samples, uint32 backfaces) noexcept {
    BakeTexelAccumulator out;
    out.sampleCount = samples;
    out.backfaceCount = backfaces;
    out.direct.incidentLighting = Vec3(8.0f, 4.0f, 2.0f);
    out.direct.shCorrection = 16.0f;
    out.direct.sh[1] = Vec3(1.0f, 2.0f, 3.0f);
    out.gathered.incidentLighting = Vec3(3.0f, 6.0f, 9.0f);
    out.gathered.sh[1] = Vec3(6.0f, 0.0f, 0.0f);
    out.stationarySky.incidentLighting = Vec3(0.0f, 0.0f, 12.0f);
    out.stationarySky.shCorrection = 6.0f;
    out.skyVisibility = Vec3(0.0f, 0.0f, 3.0f);
    return out;
}

LightmapTexelInput Resolve(const BakeTexelAccumulator& value) noexcept {
    return ResolveLightmapTexel(Span<const BakeTexelAccumulator>(&value, 1));
}

LightmapTexelState StateOf(const BakeTexelAccumulator& value) noexcept {
    return GetLightmapTexelState(Span<const BakeTexelAccumulator>(&value, 1));
}

struct Image {
    Image(Allocator& allocator, uint32 imageWidth, uint32 imageHeight) noexcept
        : texels(allocator), width(imageWidth), height(imageHeight) {
        isReady = static_cast<bool>(texels.TryResize(static_cast<usize>(imageWidth) * imageHeight));
        for (LightmapTexelValue& texel : texels) {
            Fill(texel, 1.0f);
            texel.mapped = true;
        }
    }

    static void Fill(LightmapTexelValue& texel, float value) noexcept {
        texel.coefficients[Hq] = Vec3(value, value, value);
        texel.coefficients[Hq + 1] = Vec3(value * 0.5f, 0.0f, 0.0f);
        texel.coefficients[Lq] = Vec3(value, value, value);
        texel.coefficients[Lq + 1] = Vec3(0.0f, value * 0.5f, 0.0f);
        texel.skyOcclusion = Vec3(0.0f, 0.0f, 0.5f);
    }

    LightmapTexelValue& At(uint32 x, uint32 y) noexcept {
        return texels[static_cast<usize>(y) * width + x];
    }

    // 튀는 texel을 지운 그림이다. 실패하면 빈 배열이다.
    Array<LightmapTexelValue> RemoveFireflies(const LightmapLayers& layers) noexcept {
        Array<LightmapTexelValue> out(texels.GetAllocator());
        if (!out.TryResize(texels.Size()) ||
            !RemoveLightmapFireflies(texels.View(), width, height, BakeRowRange{0, height}, layers,
                                     out.View())) {
            out.Clear();
        }

        return out;
    }

    Array<LightmapTexelValue> texels;
    uint32 width;
    uint32 height;
    bool isReady = false;
};

} // namespace

TEST(LightmapPostProcess_ResolvesOneHemisphere) {
    // 표본 8개 가운데 2개가 뒷면이다. 직접은 8로, 나머지는 6으로 나눈다.
    const BakeTexelAccumulator value = MakeAccumulator(8, 2);
    REQUIRE(StateOf(value) == LightmapTexelState::Valid);
    const LightmapTexelInput input = Resolve(value);
    CHECK(input.mapped);
    CHECK(Near(input.highQuality.incidentLighting.x, 1.0f + 0.5f));
    CHECK(Near(input.highQuality.incidentLighting.y, 0.5f + 1.0f));
    CHECK(Near(input.highQuality.incidentLighting.z, 0.25f + 1.5f));
    CHECK(Near(input.highQuality.shCorrection, 2.0f));
    CHECK(Near(input.highQuality.sh[1].x, 0.125f + 1.0f));
    CHECK(Near(input.highQuality.sh[1].z, 0.375f));

    // Stationary 하늘은 LQ에만 들어간다.
    CHECK(Near(input.lowQuality.incidentLighting.z, 0.25f + 1.5f + 2.0f));
    CHECK(Near(input.lowQuality.incidentLighting.x, 1.5f));
    CHECK(Near(input.lowQuality.shCorrection, 3.0f));
    CHECK(Near(input.skyOcclusion.z, 0.5f));
}

TEST(LightmapPostProcess_AveragesValidHemispheres) {
    BakeTexelAccumulator pair[2] = {MakeAccumulator(4, 0), MakeAccumulator(8, 0)};
    const LightmapTexelInput both = ResolveLightmapTexel(Span<const BakeTexelAccumulator>(pair));
    CHECK(Near(both.highQuality.incidentLighting.x, 0.5f * ((2.0f + 0.75f) + (1.0f + 0.375f))));

    // 묻힌 반구는 평균에서 빠진다.
    pair[1].backfaceCount = 5;
    REQUIRE(GetLightmapTexelState(Span<const BakeTexelAccumulator>(pair)) ==
            LightmapTexelState::Valid);
    const LightmapTexelInput front = ResolveLightmapTexel(Span<const BakeTexelAccumulator>(pair));
    CHECK(Near(front.highQuality.incidentLighting.x, 2.0f + 0.75f));

    pair[0].backfaceCount = 3;
    REQUIRE(GetLightmapTexelState(Span<const BakeTexelAccumulator>(pair)) ==
            LightmapTexelState::Invalid);
    const LightmapTexelInput none = ResolveLightmapTexel(Span<const BakeTexelAccumulator>(pair));
    CHECK((!none.mapped && none.highQuality.incidentLighting.x == 0.0f));
}

TEST(LightmapPostProcess_TellsEmptyFromInvalid) {
    CHECK(StateOf(BakeTexelAccumulator{}) == LightmapTexelState::Empty);

    // 표본을 모두 버린 texel은 비어 있는 것이 아니다.
    BakeTexelAccumulator rejected;
    rejected.rejectedCount = 4;
    CHECK(StateOf(rejected) == LightmapTexelState::Invalid);

    // 뒷면이 꼭 절반이면 쓴다.
    CHECK(StateOf(MakeAccumulator(8, 4)) == LightmapTexelState::Valid);
    CHECK(StateOf(MakeAccumulator(8, 5)) == LightmapTexelState::Invalid);
    CHECK(StateOf(MakeAccumulator(1, 1)) == LightmapTexelState::Invalid);
}

TEST(LightmapPostProcess_RemovesOneFirefly) {
    SystemAllocator allocator;
    constexpr uint32 Size = 7;
    Image image(allocator, Size, Size);
    REQUIRE(image.isReady);
    Image::Fill(image.At(3, 3), 50.0f);
    image.At(3, 3).coefficients[Lq] = Vec3(1.0f, 1.0f, 1.0f);
    image.At(5, 1).skyOcclusion = Vec3(0.0f, 0.9f, 0.0f);

    const LightmapLayers layers{LightmapLowQuality::Separate, true};
    const Array<LightmapTexelValue> out = image.RemoveFireflies(layers);
    REQUIRE(out.Size() == image.texels.Size());
    const LightmapTexelValue& center = out[3 * Size + 3];
    // 색과 방향이 함께 바뀐다.
    CHECK((center.coefficients[Hq].x == 1.0f && center.coefficients[Hq + 1].x == 0.5f));
    // LQ는 튀지 않았으므로 그대로다.
    CHECK((center.coefficients[Lq].x == 1.0f && center.coefficients[Lq + 1].y == 25.0f));
    // 하늘 가림은 따로 판정한다.
    CHECK(out[1 * Size + 5].skyOcclusion.z == 0.5f);
    CHECK(out[1 * Size + 5].coefficients[Hq].x == 1.0f);
    CHECK((out[0].coefficients[Hq].x == 1.0f && out[0].mapped));

    // 하늘 가림을 다루지 않으면 손대지 않고, LQ가 같으면 HQ를 복사한다.
    const Array<LightmapTexelValue> same =
        image.RemoveFireflies(LightmapLayers{LightmapLowQuality::SameAsHigh, false});
    REQUIRE(same.Size() == image.texels.Size());
    CHECK(same[1 * Size + 5].skyOcclusion.y == 0.9f);
    CHECK((same[3 * Size + 3].coefficients[Lq].x == 1.0f &&
           same[3 * Size + 3].coefficients[Lq + 1].x == 0.5f &&
           same[3 * Size + 3].coefficients[Lq + 1].y == 0.0f));
}

TEST(LightmapPostProcess_KeepsWideBrightAreas) {
    SystemAllocator allocator;
    // 5 × 5에서 밝은 texel이 count개면 어두운 것은 25 − count개다. 밝은 texel은 어두운 것이 75%를
    // 넘을 때(19개부터)만 바뀐다.
    constexpr uint32 Size = 5;
    for (const uint32 count : {6u, 7u}) {
        Image image(allocator, Size, Size);
        REQUIRE(image.isReady);
        Image::Fill(image.At(2, 2), 4.0f);
        for (uint32 index = 0; index + 1 < count; ++index) {
            Image::Fill(image.texels[index], 4.0f);
        }

        const Array<LightmapTexelValue> out = image.RemoveFireflies(LightmapLayers{});
        REQUIRE(out.Size() == image.texels.Size());
        CHECK(out[2 * Size + 2].coefficients[Hq].x == (count == 6 ? 1.0f : 4.0f));
    }

    // 1.01배보다 덜 밝으면 그대로다.
    Image image(allocator, Size, Size);
    REQUIRE(image.isReady);
    Image::Fill(image.At(2, 2), 1.009f);
    const Array<LightmapTexelValue> out = image.RemoveFireflies(LightmapLayers{});
    REQUIRE(out.Size() == image.texels.Size());
    CHECK(out[2 * Size + 2].coefficients[Hq].x == 1.009f);
}

TEST(LightmapPostProcess_FirefliesIgnoreUnmapped) {
    SystemAllocator allocator;
    constexpr uint32 Size = 5;
    Image image(allocator, Size, Size);
    REQUIRE(image.isReady);
    for (LightmapTexelValue& texel : image.texels) {
        texel.mapped = false;
    }

    // 덮인 것이 자기뿐이면 비교할 이웃이 없다.
    Image::Fill(image.At(2, 2), 9.0f);
    image.At(2, 2).mapped = true;
    const Array<LightmapTexelValue> alone = image.RemoveFireflies(LightmapLayers{});
    REQUIRE(alone.Size() == image.texels.Size());
    CHECK(alone[2 * Size + 2].coefficients[Hq].x == 9.0f);
    CHECK((!alone[0].mapped && alone[0].coefficients[Hq].x == 1.0f));

    // 덮인 넷 가운데 셋보다 밝으면 꼭 75%라 바꾸지 않고, 다섯 가운데 넷이면 바꾼다.
    for (uint32 index = 0; index < 3; ++index) {
        image.texels[index].mapped = true;
    }

    const Array<LightmapTexelValue> four = image.RemoveFireflies(LightmapLayers{});
    REQUIRE(four.Size() == image.texels.Size());
    CHECK(four[2 * Size + 2].coefficients[Hq].x == 9.0f);
    image.texels[3].mapped = true;
    const Array<LightmapTexelValue> five = image.RemoveFireflies(LightmapLayers{});
    REQUIRE(five.Size() == image.texels.Size());
    CHECK(five[2 * Size + 2].coefficients[Hq].x == 1.0f);
}

TEST(LightmapPostProcess_FirefliesByRowsMatch) {
    SystemAllocator allocator;
    constexpr uint32 Width = 13;
    constexpr uint32 Height = 9;
    constexpr uint64 Seed = 0x7a1;
    Image image(allocator, Width, Height);
    REQUIRE(image.isReady);
    RandomStream random(Seed);
    for (LightmapTexelValue& texel : image.texels) {
        const float value = random.NextFloat01();
        Image::Fill(texel, value < 0.9f ? value : value * 40.0f);
        texel.mapped = random.NextFloat01() < 0.8f;
    }

    const LightmapLayers layers{LightmapLowQuality::Separate, true};
    const Array<LightmapTexelValue> whole = image.RemoveFireflies(layers);
    REQUIRE(whole.Size() == image.texels.Size());
    Array<LightmapTexelValue> rows(allocator);
    REQUIRE(rows.TryResize(image.texels.Size()));
    // 뒤 줄부터 하나씩 해도 같다.
    for (uint32 y = Height; y-- > 0;) {
        REQUIRE(RemoveLightmapFireflies(image.texels.View(), Width, Height, BakeRowRange{y, y + 1},
                                        layers, rows.View()));
    }

    bool isSame = true;
    for (usize index = 0; index < rows.Size(); ++index) {
        isSame = isSame && rows[index].coefficients[Hq].x == whole[index].coefficients[Hq].x &&
                 rows[index].coefficients[Lq + 1].y == whole[index].coefficients[Lq + 1].y &&
                 rows[index].mapped == whole[index].mapped;
    }

    CHECK(isSame);
}

TEST(LightmapPostProcess_FirefliesRejectBadSizes) {
    SystemAllocator allocator;
    Image image(allocator, 4, 4);
    REQUIRE(image.isReady);
    Array<LightmapTexelValue> out(allocator);
    REQUIRE(out.TryResize(15));
    const LightmapLayers layers;
    auto shortOut =
        RemoveLightmapFireflies(image.texels.View(), 4, 4, BakeRowRange{0, 4}, layers, out.View());
    CHECK((!shortOut && shortOut.Error() == ErrorCode::InvalidArgument));
    REQUIRE(out.TryResize(16));
    for (const BakeRowRange rows : {BakeRowRange{0, 5}, BakeRowRange{3, 2}}) {
        auto outside = RemoveLightmapFireflies(image.texels.View(), 4, 4, rows, layers, out.View());
        CHECK((!outside && outside.Error() == ErrorCode::InvalidArgument));
    }
}

// 두 texel까지 채우고, 이웃 순서와 나누는 방법이 정한 대로다.
TEST(LightmapPostProcess_FindsHoleSources) {
    SystemAllocator allocator;
    constexpr uint32 Width = 7;
    constexpr uint32 Height = 6;
    Image image(allocator, Width, Height);
    REQUIRE(image.isReady);
    for (LightmapTexelValue& texel : image.texels) {
        texel.mapped = false;
    }

    // (0, 0)과 (2, 0)이 덮여 있다.
    image.At(0, 0).mapped = true;
    image.At(2, 0).mapped = true;
    for (const bool isReversed : {false, true}) {
        rocks::ignis::test::BakeSerialSplitter splitter(isReversed);
        Array<uint32> sources(allocator);
        REQUIRE(FindLightmapHoleSources(image.texels.View(), Width, Height, splitter, sources) ==
                ErrorCode::None);
        REQUIRE(sources.Size() == image.texels.Size());
        const auto at = [&](uint32 x, uint32 y) noexcept { return sources[y * Width + x]; };
        CHECK(at(0, 0) == 0);
        CHECK(at(2, 0) == 2);
        // 오른쪽이 왼쪽보다 먼저다.
        CHECK(at(1, 0) == 2);
        // 오른쪽의 (1, 0)과 (1, 1)은 앞 반복에 비어 있었으므로 위를 쓴다.
        CHECK(at(0, 1) == 0);
        CHECK(at(2, 1) == 2);
        // 대각도 오른쪽이 먼저다.
        CHECK(at(1, 1) == 2);
        CHECK(at(3, 1) == 2);
        // 둘째 반복이 채운 자리다.
        CHECK(at(4, 0) == 2);
        CHECK(at(4, 2) == 2);
        CHECK(at(0, 2) == 2);
        CHECK(at(1, 2) == 2);
        // 그보다 멀면 비어 있다. 줄의 끝에서 다음 줄로 넘어가지 않는다.
        CHECK(at(5, 0) == BakeNoIndex);
        CHECK(at(0, 3) == BakeNoIndex);
        CHECK(at(6, 0) == BakeNoIndex);
        CHECK(at(6, 1) == BakeNoIndex);
    }

    rocks::ignis::test::BakeSerialSplitter splitter;
    Array<uint32> sources(allocator);
    CHECK(FindLightmapHoleSources(image.texels.View(), Width, Height + 1, splitter, sources) ==
          ErrorCode::InvalidArgument);
}

TEST(LightmapPostProcess_PadsBorder) {
    SystemAllocator allocator;
    constexpr uint32 Width = 5;
    constexpr uint32 Height = 4;
    Image image(allocator, Width, Height);
    REQUIRE(image.isReady);
    for (uint32 y = 0; y < Height; ++y) {
        for (uint32 x = 0; x < Width; ++x) {
            const bool isBorder = x == 0 || y == 0 || x + 1 == Width || y + 1 == Height;
            Image::Fill(image.At(x, y), isBorder ? 0.0f : static_cast<float>(y * 10 + x));
            image.At(x, y).mapped = !isBorder;
        }
    }

    image.At(2, 1).mapped = false;
    REQUIRE(PadLightmapBorder(image.texels.View(), Width, Height));
    const auto value = [&](uint32 x, uint32 y) noexcept {
        return image.At(x, y).coefficients[Hq].x;
    };
    CHECK((value(0, 0) == 11.0f && value(4, 0) == 13.0f));
    CHECK((value(0, 3) == 21.0f && value(4, 3) == 23.0f));
    CHECK((value(2, 0) == 12.0f && value(0, 2) == 21.0f && value(4, 1) == 13.0f));
    CHECK((value(2, 2) == 22.0f && value(1, 1) == 11.0f));
    // 덮음도 안쪽을 따른다.
    CHECK((image.At(0, 0).mapped && !image.At(2, 0).mapped));
}

TEST(LightmapPostProcess_PadsShadowAndKeepsSmall) {
    float values[9] = {};
    values[4] = 0.75f;
    REQUIRE(PadLightmapBorder(Span<float>(values), 3, 3));
    for (const float value : values) {
        CHECK(value == 0.75f);
    }

    // 한 변이 2면 안쪽이 없다.
    float narrow[8] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f};
    REQUIRE(PadLightmapBorder(Span<float>(narrow), 2, 4));
    for (uint32 index = 0; index < 8; ++index) {
        CHECK(narrow[index] == static_cast<float>(index + 1));
    }

    auto wrong = PadLightmapBorder(Span<float>(narrow), 3, 3);
    CHECK((!wrong && wrong.Error() == ErrorCode::InvalidArgument));
}

// 인코딩 결과는 굽기 checksum에 들어간다. 모든 기계에서 같은 byte여야 하므로 해시를 상수로 둔다.
// 식을 일부러 바꾸면 BakePostProcessVersion과 함께 고친다.
TEST(LightmapPostProcess_EncodingIsPinned) {
    SystemAllocator allocator;
    constexpr uint32 Texels = 256;
    constexpr uint64 Seed = 0x7e2;
    RandomStream random(Seed);
    Array<LightmapTexelValue> values(allocator);
    Array<QuantizedLightmapTexel> out(allocator);
    REQUIRE((values.TryResize(Texels) && out.TryResize(Texels)));
    for (LightmapTexelValue& value : values) {
        const float scale = random.NextFloat01() * 8.0f;
        for (uint32 pair = 0; pair < LightmapCoefficientCount; pair += 2) {
            // 인자의 계산 순서는 컴파일러마다 다르므로 하나씩 뽑는다. 상수를 만든 Windows 빌드의
            // 순서(마지막 인자부터)다.
            const float green = random.NextFloat01();
            const float red = random.NextFloat01();
            value.coefficients[pair] = Vec3(red, green, 0.5f) * scale;
            const float second = random.NextFloat01() - 0.5f;
            const float first = random.NextFloat01() - 0.5f;
            value.coefficients[pair + 1] = Vec3(first, second, 0.25f);
        }

        const float skyZ = random.NextFloat01();
        const float skyX = random.NextFloat01() - 0.5f;
        value.skyOcclusion = Vec3(skyX, 0.125f, skyZ);
        value.mapped = random.NextFloat01() < 0.9f;
    }

    LightmapQuantization range;
    REQUIRE(QuantizeLightmap(values.View(), out.View(), range));
    ContentHasher hasher;
    const auto add = [&](Color color) noexcept {
        const uint8 bytes[] = {color.r, color.g, color.b, color.a};
        hasher.Update(Span<const uint8>(bytes));
    };
    for (const QuantizedLightmapTexel& texel : out) {
        for (const Color& coefficient : texel.coefficients) {
            add(coefficient);
        }

        add(texel.skyOcclusion);
        const uint8 rest[] = {texel.aoMaterialMask, texel.coverage};
        hasher.Update(Span<const uint8>(rest));
    }

    const ContentHash hash = hasher.Finish();
    constexpr uint8 Expected[] = {0xac, 0x3e, 0xdc, 0xdb, 0xa8, 0x3b, 0xfe, 0xc4};
    const auto matches = [&]() noexcept {
        for (usize index = 0; index < sizeof(Expected); ++index) {
            if (hash.bytes[index] != Expected[index]) {
                return false;
            }
        }

        return true;
    };
    CHECK(matches());
    if (!matches()) {
        char text[ContentHash::HexBytes + 1];
        hash.ToHex(text);
        printf("  hash %s\n", text);
    }
}

} // namespace rocks::test::lightmap_post_process_tests_file
