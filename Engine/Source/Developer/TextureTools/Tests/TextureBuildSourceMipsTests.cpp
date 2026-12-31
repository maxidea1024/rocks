#include "ProcessingGoldenImages.h"
#include "../Private/TextureBuildSteps.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/TextureSource.h>
#include <TextureTools/TextureBuild.h>

#include <string.h>

// 원본 mip(LeaveExistingMips) 시험이다(Docs/Design/AssetSystem 12.18 TP5a): 복사한 원본 mip에
// mip마다 같은 처리, 모자란 mip 생성, 최대 크기가 원본 mip을 따라 내려감, 출력 mip 수 규칙,
// PowerOfTwo 실패, Volume 원본 mip, byte 수·Validate. 함수 조합이라 golden 대신 같은 단계 함수로
// 만든 기대값과 비교한다(단계 함수는 TP1–TP3 golden이 UE와 대조했다).
using namespace rocks;
namespace texture_build_source_mips_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using texture_build_detail::Level;

// mip 사슬 원본(RGBA32F, mip 0부터 차례로 — 값 [−0.1, 1.2])을 만든다.
bool SourceChain(Allocator& allocator, uint32 x, uint32 y, uint32 slices, uint32 mips, bool volume,
                 uint32 seed, Array<float>& out) noexcept {
    const uint64 bytes =
        TextureSourceBytes(TextureSourceFormat::RGBA32F, x, y, slices, mips, volume);
    if (!out.TryResize(static_cast<usize>(bytes / sizeof(float)))) {
        return false;
    }

    (void)allocator;
    for (usize index = 0; index < out.Size(); ++index) {
        const uint32 h =
            pg::Hash(seed, static_cast<uint32>(index / 4), static_cast<uint32>(index % 4), 11);
        out[index] = static_cast<float>(static_cast<int>(h % 1301u) - 100) / 1000.0f;
    }

    return true;
}

TextureBuildSettings FloatSettings(uint32 x, uint32 y, uint32 slices, uint32 mips) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = slices;
    settings.sourceMips = mips;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
    settings.useNewMipFilter = true;
    return settings;
}

Span<const uint8> Bytes(const Array<float>& texels) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                             texels.Size() * sizeof(float));
}

uint32 MipSize(uint32 size, uint32 mip) noexcept {
    const uint32 shifted = size >> mip;
    return shifted == 0 ? 1 : shifted;
}

// 원본 mip m을 Level로 꺼낸다(2D·layer 평면).
bool SourceMip(Allocator& allocator, const Array<float>& texels, uint32 x, uint32 y, uint32 slices,
               bool volume, uint32 mip, Level& out) noexcept {
    const uint32 mx = MipSize(x, mip);
    const uint32 my = MipSize(y, mip);
    const uint32 mz = volume ? MipSize(slices, mip) : slices;
    if (!out.Allocate(mx, my, volume ? mz : 1, volume ? 1 : mz)) {
        return false;
    }

    (void)allocator;
    const uint64 offset =
        TextureSourceBytes(TextureSourceFormat::RGBA32F, x, y, slices, mip, volume);
    memcpy(out.texels.Data(), reinterpret_cast<const uint8*>(texels.Data()) + offset,
           out.texels.Size() * sizeof(float));
    return true;
}

// 복사 mip 처리(보정 → Bokeh 알파 → FlipGreen — 12.18 TP-D2)다.
bool Process(Allocator& allocator, const TextureBuildSettings& settings, Level& mip) noexcept {
    const auto params = texture_build_detail::build_adjust::AdjustParamsFor(settings);
    if (texture_build_detail::build_adjust::NeedAdjustColors(params)) {
        texture_build_detail::build_adjust::AdjustColors(params, mip.texels.Data(),
                                                         mip.texels.Size() / 4);
    }

    if (settings.lodGroup == TextureGroup::Bokeh &&
        !texture_build_detail::build_adjust::ComputeBokehAlpha(allocator, mip)) {
        return false;
    }

    if (settings.flipGreenChannel) {
        for (usize index = 0; index < mip.texels.Size(); index += 4) {
            mip.texels[index + 1] =
                1.0f - texture_build_detail::build_encode::Clamp01NansTo0(mip.texels[index + 1]);
        }
    }

    return true;
}

// 결과 mip들이 기대 사슬과 byte까지 같은지다.
bool SameChain(const TextureBuildResult& result, const Array<Level>& expected) noexcept {
    if (result.mips.Size() != expected.Size()) {
        return false;
    }

    for (usize mip = 0; mip < expected.Size(); ++mip) {
        const usize bytes = expected[mip].texels.Size() * sizeof(float);
        if (result.mips[mip].bytes.Size() != bytes ||
            memcmp(result.mips[mip].bytes.Data(), expected[mip].texels.Data(), bytes) != 0) {
            return false;
        }
    }

    return true;
}

// 기대 사슬: 원본 mip [start, start + copies)를 처리해 복사하고 나머지를 마지막 복사 mip에서
// 만든다.
bool ExpectedChain(Allocator& allocator, const TextureBuildSettings& settings,
                   const Array<float>& texels, bool volume, uint32 start, uint32 copies,
                   uint32 chain, Array<Level>& out) noexcept {
    if (!out.TryReserve(chain)) {
        return false;
    }

    for (uint32 copy = 0; copy < copies; ++copy) {
        Level mip(allocator);
        if (!SourceMip(allocator, texels, settings.sizeX, settings.sizeY, settings.numSlices,
                       volume, start + copy, mip)) {
            return false;
        }

        if (!Process(allocator, settings, mip)) {
            return false;
        }

        (void)out.TryPushBack(rocks::Move(mip));
    }

    return static_cast<bool>(texture_build_detail::build_mips::GenerateMipChain(
        allocator, texture_build_detail::build_mips::MipChainParamsFor(settings), out[copies - 1],
        chain - copies, out));
}

} // namespace

// 복사와 생성(12.18 TP5a): 16×8 원본 mip 셋을 LeaveExistingMips로 빌드하면 mip 0–2는 원본 mip에
// 보정·FlipGreen을 한 값, mip 3–4는 mip 2에서 만든 사슬이다(새·옛 경로).
TEST(TextureBuild_SourceMipsCopiedAndGenerated) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 3, false, 21, texels));
    for (const bool useNew : {false, true}) {
        TextureBuildSettings settings = FloatSettings(16, 8, 1, 3);
        settings.useNewMipFilter = useNew;
        settings.adjustBrightness = 1.2f;
        settings.flipGreenChannel = true;
        TextureBuildResult result(allocator);
        REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
        Array<Level> expected(allocator);
        REQUIRE(ExpectedChain(allocator, settings, texels, false, 0, 3, 5, expected));
        CHECK(SameChain(result, expected));
    }
}

// 최대 크기(12.18 TP5a — UE StartMip): 최대 8이면 원본 mip 1(8×4)부터 복사(둘)·생성(둘), 최대 2면
// 모든 원본 mip이 넘어 마지막 mip(4×2)을 줄여 하나만 쓴다.
TEST(TextureBuild_SourceMipsFollowMaxSize) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 3, false, 22, texels));
    TextureBuildSettings settings = FloatSettings(16, 8, 1, 3);
    settings.maxTextureSize = 8;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, false, 1, 2, 4, expected));
    CHECK(SameChain(result, expected));
    uint32 topX = 0;
    uint32 topY = 0;
    REQUIRE(TextureBuildTopMipSize(settings, topX, topY));
    CHECK(topX == 8 && topY == 4);

    for (const bool useNew : {false, true}) {
        settings.useNewMipFilter = useNew;
        settings.maxTextureSize = 2;
        TextureBuildResult small(allocator);
        REQUIRE(BuildTexture(allocator, settings, Bytes(texels), small));
        REQUIRE(small.mips.Size() == 2);
        CHECK(small.mips[0].sizeX == 2 && small.mips[0].sizeY == 1);
        // 기대값: 마지막 원본 mip(4×2)을 최대 크기 규칙으로 줄인 것.
        Level last(allocator);
        REQUIRE(SourceMip(allocator, texels, 16, 8, 1, false, 2, last));
        if (useNew) {
            REQUIRE(texture_build_detail::build_resize::Resample(allocator, last, 2, 1));
        } else {
            Array<Level> next(allocator);
            REQUIRE(next.TryReserve(1));
            REQUIRE(texture_build_detail::build_mips::GenerateMipChain(
                allocator, texture_build_detail::build_mips::MipChainParamsFor(settings), last, 1,
                next));
            last = rocks::Move(next[0]);
        }

        CHECK(small.mips[0].bytes.Size() == last.texels.Size() * sizeof(float) &&
              memcmp(small.mips[0].bytes.Data(), last.texels.Data(),
                     last.texels.Size() * sizeof(float)) == 0);
    }
}

// 출력 mip 수(12.18 TP5a): NoMipmaps는 mip 0 하나, LeaveExistingMips가 아니면 원본 mip 0만 써서
// 원본 mip 1개와 같은 결과, LeaveExistingMips 원본 1개는 출력 1개.
TEST(TextureBuild_SourceMipsOutputCount) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 3, false, 23, texels));
    TextureBuildSettings settings = FloatSettings(16, 8, 1, 3);
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    CHECK(result.mips.Size() == 1 && result.mips[0].sizeX == 16);

    settings.mipGenSettings = TextureMipGenSettings::SimpleAverage;
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    TextureBuildSettings single = settings;
    single.sourceMips = 1;
    const usize mip0Floats = 16 * 8 * 4;
    TextureBuildResult reference(allocator);
    REQUIRE(BuildTexture(allocator, single,
                         Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                           mip0Floats * sizeof(float)),
                         reference));
    REQUIRE(result.mips.Size() == reference.mips.Size());
    for (usize mip = 0; mip < result.mips.Size(); ++mip) {
        CHECK(result.mips[mip].bytes.Size() == reference.mips[mip].bytes.Size() &&
              memcmp(result.mips[mip].bytes.Data(), reference.mips[mip].bytes.Data(),
                     reference.mips[mip].bytes.Size()) == 0);
    }

    single.mipGenSettings = TextureMipGenSettings::LeaveExistingMips;
    REQUIRE(BuildTexture(allocator, single,
                         Span<const uint8>(reinterpret_cast<const uint8*>(texels.Data()),
                                           mip0Floats * sizeof(float)),
                         reference));
    CHECK(reference.mips.Size() == 1);
}

// PowerOfTwo(12.18 TP5a — UE TCM 4181–4194): LeaveExistingMips에서 크기를 바꾸면 InvalidSetting,
// 이미 2의 거듭제곱이라 바꾸지 않으면 성공한다.
TEST(TextureBuild_SourceMipsPowerOfTwo) {
    SystemAllocator allocator;
    Array<float> odd(allocator);
    REQUIRE(SourceChain(allocator, 12, 6, 1, 2, false, 24, odd));
    TextureBuildSettings settings = FloatSettings(12, 6, 1, 2);
    settings.powerOfTwoMode = TexturePowerOfTwoSetting::PadToPowerOfTwo;
    TextureBuildResult result(allocator);
    CHECK(!BuildTexture(allocator, settings, Bytes(odd), result) &&
          result.failure.code == AssetDiagnosticCode::InvalidSetting);
    Array<float> even(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 2, false, 25, even));
    TextureBuildSettings pow2 = FloatSettings(16, 8, 1, 2);
    pow2.powerOfTwoMode = TexturePowerOfTwoSetting::PadToPowerOfTwo;
    REQUIRE(BuildTexture(allocator, pow2, Bytes(even), result));
    CHECK(result.mips.Size() == 5);
}

// Volume 원본 mip(12.18 TP5a): 깊이도 줄어드는 배치(4×4×4, 2×2×2)를 복사하고 1×1×1을 만든다.
TEST(TextureBuild_SourceMipsVolume) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 4, 4, 4, 2, true, 26, texels));
    TextureBuildSettings settings = FloatSettings(4, 4, 4, 2);
    settings.dimension = TextureDimension::Volume;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, true, 0, 2, 3, expected));
    CHECK(SameChain(result, expected));
    CHECK(result.mips[1].sizeZ == 2 && result.mips[2].sizeZ == 1);
}

// Cube 원본 mip(12.18 TP5a — slice는 그대로, mip마다 면 여섯)과 쿠킹 편향: 편향 1이면 복사 mip
// 0을 버린 나머지가 같다.
TEST(TextureBuild_SourceMipsCubeAndLodBias) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 8, 8, 6, 2, false, 28, texels));
    TextureBuildSettings settings = FloatSettings(8, 8, 6, 2);
    settings.dimension = TextureDimension::TextureCube;
    settings.adjustHue = 40.0f;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, false, 0, 2, 4, expected));
    CHECK(SameChain(result, expected));

    settings.lodBias = 1;
    TextureBuildResult biased(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), biased));
    REQUIRE(biased.mips.Size() == expected.Size() - 1);
    for (usize mip = 0; mip < biased.mips.Size(); ++mip) {
        const Level& level = expected[mip + 1];
        CHECK(biased.mips[mip].bytes.Size() == level.texels.Size() * sizeof(float) &&
              memcmp(biased.mips[mip].bytes.Data(), level.texels.Data(),
                     biased.mips[mip].bytes.Size()) == 0);
    }

    CHECK(TextureSourceBytes(TextureSourceFormat::RGBA32F, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 1,
                             false) == 0);
}

// alpha coverage와 원본 mip(12.18.4 보강 — UE GenerateMipChain은 복사 mip을 건드리지 않고 마지막
// 복사 mip에서 목표를 재어 생성 mip만 늘린다): 복사 mip 둘은 원본 그대로, 생성 mip은 coverage
// 사슬이고, coverage를 끈 빌드와 다르다.
TEST(TextureBuild_SourceMipsAlphaCoverage) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 32, 32, 1, 2, false, 29, texels));
    TextureBuildSettings settings = FloatSettings(32, 32, 1, 2);
    settings.alphaCoverage = true;
    settings.alphaCoverageThresholds = Vec4{0.0f, 0.0f, 0.0f, 0.5f};
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, false, 0, 2, 6, expected));
    CHECK(SameChain(result, expected));

    TextureBuildSettings plain = settings;
    plain.alphaCoverage = false;
    plain.alphaCoverageThresholds = Vec4{};
    TextureBuildResult uncovered(allocator);
    REQUIRE(BuildTexture(allocator, plain, Bytes(texels), uncovered));
    REQUIRE(uncovered.mips.Size() == result.mips.Size());
    for (usize mip = 0; mip < 2; ++mip) {
        CHECK(memcmp(uncovered.mips[mip].bytes.Data(), result.mips[mip].bytes.Data(),
                     result.mips[mip].bytes.Size()) == 0);
    }

    bool scaled = false;
    for (usize mip = 2; mip < result.mips.Size(); ++mip) {
        scaled = scaled || memcmp(uncovered.mips[mip].bytes.Data(), result.mips[mip].bytes.Data(),
                                  result.mips[mip].bytes.Size()) != 0;
    }

    CHECK(scaled);
}

// Volume 최대 크기(12.18.4 보강 — UE StartMip): 8×8×8 원본 mip 둘에 최대 4면 원본 mip 1(4×4×4)부터
// 복사하고 깊이도 따라 줄어든 사슬(4·2·1)이다.
TEST(TextureBuild_SourceMipsVolumeStartMip) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 8, 8, 8, 2, true, 30, texels));
    TextureBuildSettings settings = FloatSettings(8, 8, 8, 2);
    settings.dimension = TextureDimension::Volume;
    settings.maxTextureSize = 4;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, true, 1, 1, 3, expected));
    CHECK(SameChain(result, expected));
    REQUIRE(result.mips.Size() == 3);
    CHECK(result.mips[0].sizeX == 4 && result.mips[0].sizeZ == 4 && result.mips[1].sizeZ == 2);
}

// mip별 Bokeh 알파(12.18.4 보강 — UE TCM 4593: 복사 mip마다 ComputeBokehAlpha): 복사 mip 셋은
// 각자의 평균 휘도로 알파를 받고, 생성 mip은 마지막 복사 mip에서 만든다.
TEST(TextureBuild_SourceMipsBokehPerMip) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 3, false, 31, texels));
    TextureBuildSettings settings = FloatSettings(16, 8, 1, 3);
    settings.lodGroup = TextureGroup::Bokeh;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, Bytes(texels), result));
    Array<Level> expected(allocator);
    REQUIRE(ExpectedChain(allocator, settings, texels, false, 0, 3, 5, expected));
    CHECK(SameChain(result, expected));

    // mip 1의 알파는 mip 0에서 만든 값이 아니라 원본 mip 1에서 잰 값이다.
    Level own(allocator);
    REQUIRE(SourceMip(allocator, texels, 16, 8, 1, false, 1, own));
    REQUIRE(texture_build_detail::build_adjust::ComputeBokehAlpha(allocator, own));
    CHECK(memcmp(result.mips[1].bytes.Data(), own.texels.Data(), result.mips[1].bytes.Size()) == 0);
}

// 입력 계약(12.18 TP5a): 원본 byte가 mip 사슬 합과 다르면 InvalidSource, Validate는 mip 수 0과 사슬
// 길이 초과를 거부한다.
TEST(TextureBuild_SourceMipsContract) {
    SystemAllocator allocator;
    Array<float> texels(allocator);
    REQUIRE(SourceChain(allocator, 16, 8, 1, 3, false, 27, texels));
    TextureBuildSettings settings = FloatSettings(16, 8, 1, 4);
    TextureBuildResult result(allocator);
    CHECK(!BuildTexture(allocator, settings, Bytes(texels), result) &&
          result.failure.code == AssetDiagnosticCode::InvalidSource);

    TextureSource source;
    source.format = TextureSourceFormat::RGBA32F;
    source.sizeX = 16;
    source.sizeY = 8;
    source.numSlices = 1;
    for (const uint32 mips : {1u, 5u}) {
        source.numMips = mips;
        CHECK(TextureSource::Validate(source));
    }

    for (const uint32 mips : {0u, 6u}) {
        source.numMips = mips;
        CHECK(!TextureSource::Validate(source));
    }

    CHECK(TextureSourceBytes(TextureSourceFormat::G8, 16, 8, 1, 5, false) == 128 + 32 + 8 + 2 + 1);
    CHECK(TextureSourceBytes(TextureSourceFormat::G8, 4, 4, 4, 3, true) == 64 + 8 + 1);
    CHECK(TextureSourceBytes(TextureSourceFormat::G8, 4, 4, 6, 2, false) == 96 + 24);
}

} // namespace texture_build_source_mips_tests_file
