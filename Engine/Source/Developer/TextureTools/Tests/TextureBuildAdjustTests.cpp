#include "AdjustGoldenImages.h"
#include "ProcessingGoldenSupport.h"
#include "../Private/TextureBuildSteps.h"
#include "../Private/TextureUeMath.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// 색 보정·chroma key·Bokeh·알파 판정 시험이다(Docs/Design/AssetSystem 12.18 TP2b): UE 원본
// probe(Tools/TextureProcessingProbe) 기준 판 golden과 byte까지 같고(경우 표는
// AdjustGoldenImages.h), BuildTexture가 보정 → Bokeh → FlipGreen 순서로 적용하며, 알파 판정이
// 보정·chroma key를 반영하고, 행 병렬·할당 실패에서도 결과가 같다.
using namespace rocks;
namespace texture_build_adjust_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using test::processing_golden::SameBits;
using texture_build_detail::Level;
using texture_build_detail::UePow;
using texture_build_detail::build_adjust::AdjustColors;
using texture_build_detail::build_adjust::AdjustLevel;
using texture_build_detail::build_adjust::AdjustParams;
using texture_build_detail::build_adjust::AlphaRange;
using texture_build_detail::build_adjust::AlphaTransparent;
using texture_build_detail::build_adjust::ComputeBokehAlpha;
using texture_build_detail::build_adjust::NeedAdjustColors;
using texture_build_detail::build_adjust::SourceAlphaRange;

constexpr StringView AdjustGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/AdjustGolden.bin";
constexpr uint32 AdjustGoldenVersion = 1;
constexpr uint32 QuietNanBits = 0x7FC00000u;
constexpr uint32 InfinityBits = 0x7F800000u;

AdjustParams ParamsFor(const pg::AdjustCase& one) noexcept {
    AdjustParams params;
    params.brightness = one.brightness;
    params.brightnessCurve = one.brightnessCurve;
    params.vibrance = one.vibrance;
    params.saturation = one.saturation;
    params.rgbCurve = one.rgbCurve;
    params.hue = one.hue;
    params.minAlpha = one.minAlpha;
    params.maxAlpha = one.maxAlpha;
    params.chromaKey = one.chromaKey;
    params.chromaKeyThreshold = one.chromaKeyThreshold;
    params.chromaKeyColor = Color{one.key[0], one.key[1], one.key[2], one.key[3]};
    params.hdrSource = one.hdrSource;
    params.useNewMipFilter = one.useNewMipFilter;
    return params;
}

// 키 색 디코딩이다(UE FLinearColor(FColor) — TP2a 표).
void DecodeKey(const pg::AdjustCase& one, float* key) noexcept {
    key[0] = texture_build_detail::UeSrgbToLinearTable[one.key[0]];
    key[1] = texture_build_detail::UeSrgbToLinearTable[one.key[1]];
    key[2] = texture_build_detail::UeSrgbToLinearTable[one.key[2]];
    key[3] = texture_build_detail::UeUnorm8ToFloat(one.key[3]);
}

bool OpenGolden(Array<uint8>& file, Reader& reader) noexcept {
    if (!LoadGolden(AdjustGoldenPath, file)) {
        return false;
    }

    reader = Reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    return reader.ok && memcmp(magic.Data(), "RTPA", 4) == 0 &&
           reader.U32() == AdjustGoldenVersion;
}

// golden 보정 묶음을 건너뛴다(뒤 묶음을 읽는 시험용).
bool SkipAdjust(Reader& reader) noexcept {
    const uint32 cases = reader.U32();
    for (uint32 index = 0; index < cases && reader.ok; ++index) {
        (void)reader.U32();
        const uint32 count = reader.U32();
        (void)reader.Take(usize{count} * 4 * sizeof(float));
    }

    return reader.ok && cases == pg::AdjustCaseCount;
}

bool SkipBokeh(Reader& reader) noexcept {
    const uint32 cases = reader.U32();
    for (uint32 index = 0; index < cases && reader.ok; ++index) {
        const uint32 count = reader.U32();
        (void)reader.Take(usize{count} * 4 * sizeof(float));
    }

    return reader.ok && cases == pg::BokehCaseCount;
}

bool LevelOf(uint32 width, uint32 height, uint32 layers, const float* texels,
             Level& out) noexcept {
    if (!out.Allocate(width, height, 1, layers)) {
        return false;
    }

    memcpy(out.texels.Data(), texels, out.texels.Size() * sizeof(float));
    return true;
}

// 잡음 그림(값 [−0.2, 1.3]) — 병렬·BuildTexture 시험용.
void Noise(uint32 seed, float* texels, usize floats) noexcept {
    for (usize index = 0; index < floats; ++index) {
        const uint32 h = pg::Hash(seed, static_cast<uint32>(index / 4),
                                  static_cast<uint32>(index % 4), 9);
        texels[index] = static_cast<float>(static_cast<int>(h % 1501u) - 200) / 1000.0f;
    }
}

} // namespace

// 보정(12.18 TP2b): 모든 경우(묶음 × 새·옛 × LDR·HDR, chroma key, 음수 밝기)의 NeedAdjust와 보정한
// RGBA가 UE AdjustColorsNew·Old와 bit까지 같다.
TEST(TextureBuild_AdjustColorsMatchUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    REQUIRE(reader.U32() == pg::AdjustCaseCount);
    for (uint32 index = 0; index < pg::AdjustCaseCount; ++index) {
        const pg::AdjustCase one = pg::AdjustCaseAt(index);
        const AdjustParams params = ParamsFor(one);
        float key[4];
        DecodeKey(one, key);
        float texels[pg::AdjustMaxTexels * 4];
        const uint32 count = one.sizeX * one.sizeY;
        REQUIRE(count <= pg::AdjustMaxTexels);
        pg::GenerateAdjust(one, key, texels);
        AdjustColors(params, texels, count);
        const bool need = reader.U32() != 0;
        REQUIRE(reader.U32() == count);
        uint32 mismatches = 0;
        for (uint32 value = 0; value < count * 4; ++value) {
            mismatches += SameBits(texels[value], reader.F32()) ? 0 : 1;
        }

        if (mismatches != 0 || need != NeedAdjustColors(params)) {
            fprintf(stderr, "adjust case %u (%s, new %d, hdr %d): %u floats differ\n", index,
                    one.name, one.useNewMipFilter ? 1 : 0, one.hdrSource ? 1 : 0, mismatches);
        }

        CHECK(mismatches == 0 && need == NeedAdjustColors(params));
    }

    REQUIRE(reader.ok);
}

// Bokeh(12.18 TP2b): 평균(행 합 → 행 순서 합 × 1/화소 수)·배율·A = 휘도가 UE ComputeBokehAlpha와
// bit까지 같다(다층·음수·평균 휘도 < 0.001·1×1).
TEST(TextureBuild_BokehAlphaMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    REQUIRE(SkipAdjust(reader));
    REQUIRE(reader.U32() == pg::BokehCaseCount);
    for (const pg::BokehCase& one : pg::BokehCases) {
        float texels[pg::BokehMaxTexels * 4];
        const uint32 count = one.sizeX * one.sizeY * one.slices;
        REQUIRE(count <= pg::BokehMaxTexels);
        pg::GenerateBokeh(one, texels);
        Level level(allocator);
        REQUIRE(LevelOf(one.sizeX, one.sizeY, one.slices, texels, level));
        REQUIRE(ComputeBokehAlpha(allocator, level));
        REQUIRE(reader.U32() == count);
        uint32 mismatches = 0;
        for (uint32 value = 0; value < count * 4; ++value) {
            mismatches += SameBits(level.texels[value], reader.F32()) ? 0 : 1;
        }

        if (mismatches != 0) {
            fprintf(stderr, "bokeh case %s: %u floats differ\n", one.name, mismatches);
        }

        CHECK(mismatches == 0);
    }

    REQUIRE(reader.ok);
}

// 원본 알파 min·max(12.18 TP2b): 화소 수 32 이하(한 줄)·초과(행 접기), NaN 위치(첫·가운데·끝·한
// 행), ±Inf, ±0이 UE ComputeChannelLinearMinMax_Generic + 층 접기와 bit까지 같다.
TEST(TextureBuild_SourceAlphaRangeMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    REQUIRE(SkipAdjust(reader) && SkipBokeh(reader));
    REQUIRE(reader.U32() == pg::AlphaRangeCaseCount);
    for (const pg::AlphaRangeCase& one : pg::AlphaRangeCases) {
        float texels[pg::AlphaRangeMaxTexels * 4];
        REQUIRE(one.sizeX * one.sizeY * one.slices <= pg::AlphaRangeMaxTexels);
        pg::GenerateAlphaRange(one, platform::BitCast<float>(QuietNanBits),
                               platform::BitCast<float>(InfinityBits), texels);
        Level level(allocator);
        REQUIRE(LevelOf(one.sizeX, one.sizeY, one.slices, texels, level));
        const AlphaRange range = SourceAlphaRange(level);
        const float minimum = reader.F32();
        const float maximum = reader.F32();
        const bool same = SameBits(range.minimum, minimum) && SameBits(range.maximum, maximum);
        if (!same) {
            fprintf(stderr, "alpha range case %s differs\n", one.name);
        }

        CHECK(same);
    }

    REQUIRE(reader.ok);
}

// 알파 판정(12.18 TP2b): chroma key·Bokeh·보정 Lerp(새 경로 자름·옛 경로 자르지 않음·역전)·문턱·
// NeedAdjust 경계·층 접기 값이 UE DetermineAlphaChannelTransparency와 같다.
TEST(TextureBuild_AlphaJudgeMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    Reader reader{};
    REQUIRE(OpenGolden(file, reader));
    REQUIRE(SkipAdjust(reader) && SkipBokeh(reader));
    const uint32 ranges = reader.U32();
    (void)reader.Take(usize{ranges} * 2 * sizeof(float));
    REQUIRE(reader.U32() == pg::AlphaJudgeCaseCount);
    for (const pg::AlphaJudgeCase& one : pg::AlphaJudgeCases) {
        pg::AdjustCase adjust =
            pg::MakeSetCase(pg::AdjustSets[one.adjustSet], one.useNewMipFilter, one.hdrSource);
        adjust.chromaKey = one.chromaKey;
        const bool known = reader.U32() != 0;
        const bool expected = reader.U32() != 0;
        const bool judged =
            AlphaTransparent(ParamsFor(adjust), one.bokeh, AlphaRange{one.minimum, one.maximum});
        if (!known || judged != expected) {
            fprintf(stderr, "alpha judge case %s differs\n", one.name);
        }

        CHECK(known && judged == expected);
    }

    REQUIRE(reader.ok && reader.at == file.Size());
}

// Pow helper(12.18 TP2b): powf(C99 부록 F)와 같은 특수값과 음수 밑 정수 지수.
TEST(TextureBuild_UePowSpecialValues) {
    const float inf = HUGE_VALF;
    CHECK(UePow(-2.0f, 3.0f) == -8.0f && UePow(-2.0f, 2.0f) == 4.0f);
    CHECK(UePow(-0.5f, 5.0f) == -0.03125f && UePow(-3.0f, -1.0f) == -1.0f / 3.0f);
    CHECK(isnan(UePow(-2.0f, 0.5f)));
    CHECK(UePow(-1.0f, inf) == 1.0f && UePow(-1.0f, -inf) == 1.0f);
    CHECK(UePow(-0.5f, -inf) == inf && UePow(-0.5f, inf) == 0.0f && UePow(-2.0f, inf) == inf);
    CHECK(UePow(-0.0f, -3.0f) == -inf && UePow(-0.0f, -2.0f) == inf);
    CHECK(UePow(0.0f, -3.0f) == inf && UePow(0.0f, -0.5f) == inf);
    CHECK(UePow(-0.0f, 3.0f) == 0.0f && signbit(UePow(-0.0f, 3.0f)));
    CHECK(UePow(-0.0f, 2.0f) == 0.0f && !signbit(UePow(-0.0f, 2.0f)));
    CHECK(UePow(-inf, 3.0f) == -inf && UePow(-inf, 2.0f) == inf && UePow(-inf, 0.5f) == inf);
    CHECK(UePow(-inf, -3.0f) == 0.0f && signbit(UePow(-inf, -3.0f)));
    CHECK(UePow(-inf, -2.0f) == 0.0f && !signbit(UePow(-inf, -2.0f)));
    const float nan = platform::BitCast<float>(QuietNanBits);
    CHECK(UePow(nan, 0.0f) == 1.0f && UePow(1.0f, nan) == 1.0f && isnan(UePow(nan, 2.0f)));
    // 2^24 이상 지수는 짝수, 2^23 이상은 정수다.
    CHECK(UePow(-1.0f, 16777216.0f) == 1.0f && UePow(-1.0f, 8388609.0f) == -1.0f);
    CHECK(UePow(4.0f, 0.5f) == 2.0f && UePow(2.0f, 10.0f) == 1024.0f);
}

// BuildTexture 경로(12.18 TP-D2·TP2b): RGBA32F 원본(HDR — HDR_F32 출력은 양자화 없음)에 보정 →
// Bokeh → FlipGreen을 직접 적용한 값과 쿠킹 mip 0이 같고, 8비트 sRGB 원본 + chroma key·보정은 UE 표로
// 디코딩한 뒤 보정한 값과 같다.
TEST(TextureBuild_AdjustThroughBuildTexture) {
    SystemAllocator allocator;
    constexpr uint32 Width = 13;
    constexpr uint32 Height = 9;
    constexpr usize Floats = usize{Width} * Height * 4;
    for (const bool useNew : {false, true}) {
        for (const bool bokeh : {false, true}) {
            float texels[Floats];
            Noise(useNew ? 31 : 32, texels, Floats);
            TextureBuildSettings settings;
            settings.format = TextureSourceFormat::RGBA32F;
            settings.sizeX = Width;
            settings.sizeY = Height;
            settings.numSlices = 1;
            settings.srgb = false;
            settings.compression = TextureCompressionSettings::HDR_F32;
            settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
            settings.useNewMipFilter = useNew;
            settings.flipGreenChannel = true;
            settings.adjustBrightness = 1.4f;
            settings.adjustHue = 33.0f;
            settings.adjustMinAlpha = 0.1f;
            settings.lodGroup = bokeh ? TextureGroup::Bokeh : TextureGroup::World;
            const Span<const uint8> pixels(reinterpret_cast<const uint8*>(texels),
                                           sizeof(texels));
            TextureBuildResult result(allocator);
            REQUIRE(BuildTexture(allocator, settings, pixels, result));
            REQUIRE(result.pixelFormat == graphics::PixelFormat::RGBA32Float);
            REQUIRE(result.mips.Size() == 1 && result.mips[0].bytes.Size() == sizeof(texels));

            Level expected(allocator);
            REQUIRE(LevelOf(Width, Height, 1, texels, expected));
            const AdjustParams params =
                texture_build_detail::build_adjust::AdjustParamsFor(settings);
            REQUIRE(params.hdrSource && NeedAdjustColors(params));
            AdjustColors(params, expected.texels.Data(), usize{Width} * Height);
            if (bokeh) {
                REQUIRE(ComputeBokehAlpha(allocator, expected));
            }

            for (usize index = 0; index < Floats; index += 4) {
                float& green = expected.texels[index + 1];
                green = 1.0f - texture_build_detail::build_encode::Clamp01NansTo0(green);
            }

            CHECK(memcmp(result.mips[0].bytes.Data(), expected.texels.Data(), sizeof(texels)) ==
                  0);
        }
    }

    // 8비트 sRGB·선형 원본 + chroma key(키 색 그대로인 texel은 투명 — 키 색은 원본 sRGB와 무관하게
    // sRGB 표로 디코딩하므로 선형 원본에서는 같은 byte도 키와 다르다) + 색조.
    constexpr uint32 Texels = Width * Height;
    uint8 bytes[Texels * 4];
    for (uint32 index = 0; index < Texels * 4; ++index) {
        bytes[index] = static_cast<uint8>(pg::Hash(77, index / 4, index % 4, 3) % 256u);
    }

    const Color keyColor{200, 30, 90, 255};
    for (uint32 index = 0; index < Texels; index += 3) {
        bytes[index * 4 + 0] = keyColor.r;
        bytes[index * 4 + 1] = keyColor.g;
        bytes[index * 4 + 2] = keyColor.b;
        bytes[index * 4 + 3] = keyColor.a;
    }

    for (const uint32 mode : {0u, 1u, 2u, 3u}) {
        const bool useNew = (mode & 1u) != 0;
        const bool srgb = (mode & 2u) == 0;
        TextureBuildSettings settings;
        settings.format = TextureSourceFormat::RGBA8;
        settings.sizeX = Width;
        settings.sizeY = Height;
        settings.numSlices = 1;
        settings.srgb = srgb;
        settings.compression = TextureCompressionSettings::HDR_F32;
        settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
        settings.useNewMipFilter = useNew;
        settings.chromaKey = true;
        settings.chromaKeyColor = keyColor;
        settings.adjustHue = -50.0f;
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, settings, Span<const uint8>(bytes), result));
        REQUIRE(result.mips.Size() == 1 && result.mips[0].bytes.Size() == Floats * sizeof(float));
        float expected[Floats];
        for (uint32 index = 0; index < Texels * 4; ++index) {
            expected[index] = index % 4 == 3 || !srgb
                                  ? texture_build_detail::UeUnorm8ToFloat(bytes[index])
                                  : texture_build_detail::UeSrgbToLinearTable[bytes[index]];
        }

        const AdjustParams params = texture_build_detail::build_adjust::AdjustParamsFor(settings);
        REQUIRE(!params.hdrSource);
        AdjustColors(params, expected, Texels);
        CHECK(memcmp(result.mips[0].bytes.Data(), expected, sizeof(expected)) == 0);
        const float* cooked = reinterpret_cast<const float*>(result.mips[0].bytes.Data());
        CHECK((cooked[3] == 0.0f && cooked[0] == 0.0f) == srgb);
    }
}

// 알파 판정으로 AutoDXT 형식이 바뀐다(12.17.5 3, 12.18 TP2b): 불투명 8비트 원본이 보정 알파
// 범위·역전·chroma key로 투명이 되고, 1e-4 이내 보정은 판정을 바꾸지 않는다.
TEST(TextureBuild_AdjustAlphaChangesFormat) {
    SystemAllocator allocator;
    constexpr uint32 Size = 8;
    uint8 bytes[Size * Size * 4];
    for (uint32 index = 0; index < Size * Size * 4; ++index) {
        bytes[index] = index % 4 == 3 ? 255 : static_cast<uint8>(index * 7);
    }

    struct Case {
        float minAlpha;
        float maxAlpha;
        bool chromaKey;
        bool expected;
    };
    const Case cases[] = {
        {0.0f, 1.0f, false, false},  {0.0f, 0.5f, false, true}, {0.2f, 0.8f, false, true},
        {0.9f, 0.1f, false, true},   {0.0f, 1.0f, true, true},  {0.00009f, 0.99995f, false, false},
        {0.5f, 1.0f, false, false},
    };
    for (const bool useNew : {false, true}) {
        for (const Case& one : cases) {
            TextureBuildSettings settings;
            settings.format = TextureSourceFormat::RGBA8;
            settings.sizeX = Size;
            settings.sizeY = Size;
            settings.numSlices = 1;
            settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
            settings.useNewMipFilter = useNew;
            settings.adjustMinAlpha = one.minAlpha;
            settings.adjustMaxAlpha = one.maxAlpha;
            settings.chromaKey = one.chromaKey;
            TextureBuildResult result(allocator);
            REQUIRE(BuildTexture(allocator, settings, Span<const uint8>(bytes), result));
            CHECK(result.alphaTransparent == one.expected);
            CHECK(result.pixelFormat == (one.expected ? graphics::PixelFormat::BC3UnormSrgb
                                                      : graphics::PixelFormat::BC1UnormSrgb));
        }
    }
}

// 행 병렬(12.18 TP2b): 보정·Bokeh가 scheduler 참여자 1(없음)·2·5에서 byte까지 같다(여러 batch).
TEST(TextureBuild_AdjustParallelMatchesSerial) {
    SystemAllocator allocator;
    constexpr uint32 Width = 150;
    constexpr uint32 Height = 130;
    constexpr uint32 Layers = 2;
    Array<float> texels(allocator);
    REQUIRE(texels.TryResize(usize{Width} * Height * Layers * 4));
    Noise(55, texels.Data(), texels.Size());
    AdjustParams params;
    params.brightness = 1.2f;
    params.vibrance = 0.4f;
    params.hue = 100.0f;
    params.rgbCurve = 0.7f;
    params.chromaKey = true;
    Level serial(allocator);
    REQUIRE(LevelOf(Width, Height, Layers, texels.Data(), serial));
    REQUIRE(AdjustLevel(params, serial));
    REQUIRE(ComputeBokehAlpha(allocator, serial));
    const uint32 workerCounts[] = {1, 4};
    for (uint32 workers : workerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        TextureBuildExecution execution;
        execution.scheduler = &scheduler;
        execution.scratch = &allocator;
        for (const bool useNew : {false, true}) {
            params.useNewMipFilter = useNew;
            Level expected(allocator);
            REQUIRE(LevelOf(Width, Height, Layers, texels.Data(), expected));
            REQUIRE(AdjustLevel(params, expected));
            REQUIRE(ComputeBokehAlpha(allocator, expected));
            Level parallel(allocator);
            REQUIRE(LevelOf(Width, Height, Layers, texels.Data(), parallel));
            REQUIRE(AdjustLevel(params, parallel, execution));
            REQUIRE(ComputeBokehAlpha(allocator, parallel, execution));
            CHECK(memcmp(expected.texels.Data(), parallel.texels.Data(),
                         expected.texels.Size() * sizeof(float)) == 0);
        }

        REQUIRE(scheduler.Shutdown());
    }

    // 보정이 필요 없으면 그대로다.
    Level untouched(allocator);
    REQUIRE(LevelOf(Width, Height, Layers, texels.Data(), untouched));
    REQUIRE(AdjustLevel(AdjustParams{}, untouched));
    CHECK(memcmp(untouched.texels.Data(), texels.Data(), texels.Size() * sizeof(float)) == 0);
}

// 할당 실패(12.18 TP2b): Bokeh 행 합 배열이 실패하면 OutOfMemory이고 그림은 그대로다. BuildTexture
// Bokeh 경로의 모든 할당 지점도 OutOfMemory로 끝난다.
TEST(TextureBuild_BokehAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    float texels[5 * 4 * 4];
    Noise(66, texels, sizeof(texels) / sizeof(float));
    Level level(system);
    REQUIRE(LevelOf(5, 4, 1, texels, level));
    failing.FailOnAttempt(1);
    auto computed = ComputeBokehAlpha(failing, level);
    failing.DisableFailure();
    CHECK(!computed && computed.Error() == ErrorCode::OutOfMemory);
    CHECK(memcmp(level.texels.Data(), texels, sizeof(texels)) == 0);

    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = 5;
    settings.sizeY = 4;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.lodGroup = TextureGroup::Bokeh;
    settings.adjustSaturation = 0.5f;
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(texels), sizeof(texels));
    TextureBuildResult expected(system);
    REQUIRE(BuildTexture(system, settings, pixels, expected));
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        TextureBuildResult result(failing);
        auto built = BuildTexture(failing, settings, pixels, result);
        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(built);
            break;
        }

        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 3);
}

} // namespace texture_build_adjust_tests_file
