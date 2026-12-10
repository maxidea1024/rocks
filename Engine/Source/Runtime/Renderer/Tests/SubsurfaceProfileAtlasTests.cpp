#include "../../../../Shaders/Shared/SubsurfaceProfileLayout.h"
#include "SubsurfaceProfileAtlasGolden.h"

#include <Core/Containers/Span.h>
#include <MaterialSchema/SubsurfaceProfileMath.h>
#include <MaterialSchema/SubsurfaceProfileSettings.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SubsurfaceProfileAtlas.h>
#include <TestSupport/Test.h>

// RS9b1b2 시험이다(Docs/Design/Renderer 32.6.5절): atlas 행이 UE CreateTexture 식을 독립으로
// 옮긴 Python 값(golden)과 같다 — 행 0(기본 사람 피부)과 시험 profile 둘(Scaled: Separable·
// world 단위·이중 반사, Wide: DMFP 인코딩 상한 자름·표본 채널에 따라 a가 갈림), 표본 채널 둘.
// 양자화 경계 가까운 칸(golden의 NearBoundary — libm·연산 순서의 1 ulp가 잘라낸 값을 옮길 수
// 있다)은 ±1, 나머지는 bit 같다(이 profile들은 자른 값이 없다). Float16 갈래, 범위 밖 값 자름과
// 그 수(UE 설정 범위 안의 커널 반지름 포화, NaN), 크기 검사.
using namespace rocks;

namespace subsurface_profile_atlas_tests_file {

namespace golden = render::subsurface_atlas_golden;
using render::SubsurfaceAtlasEncoding;
using render::SubsurfaceSamplingChannel;

// 표본 채널 차이가 나는 칸(Wide — 표면 albedo a와 DMFP a)이다.
constexpr usize WideAlbedoAlpha = render::SubsurfaceSurfaceAlbedoColumn * 4 + 3;
constexpr usize WideDmfpAlpha = render::SubsurfaceDiffuseMeanFreePathColumn * 4 + 3;
// golden NearBoundary 목록이 비었음을 뜻하는 표지다.
constexpr uint16 NoNearBoundary = 0xffff;
// Float16 갈래의 uint16 → [0, 1] 배율(UE PlatformFloatScale)이다.
constexpr float Float16FromUnormScale = 1.0f / 65535.0f;

LinearColor Color(float r, float g, float b) noexcept {
    return LinearColor(r, g, b, 1.0f);
}

// Tools/SubsurfaceProfileGolden ue_subsurface.py scaled_profile과 같은 값이다.
material::SubsurfaceProfileSettings ScaledProfile() noexcept {
    material::SubsurfaceProfileSettings s;
    s.surfaceAlbedo = Color(0.6f, 0.45f, 0.3f);
    s.meanFreePathColor = Color(0.4f, 1.0f, 0.7f);
    s.meanFreePathDistance = 3.5f;
    s.worldUnitScale = 0.5f;
    s.tint = Color(0.9f, 0.8f, 0.7f);
    s.boundaryColorBleed = Color(0.8f, 0.9f, 1.0f);
    s.implementation = material::SubsurfaceImplementation::Separable;
    s.extinctionScale = 2.0f;
    s.normalScale = 0.2f;
    s.distanceScale = 2.0f;
    s.scatteringDistribution = 0.5f;
    s.ior = 1.4f;
    s.roughness0 = 0.6f;
    s.roughness1 = 1.6f;
    s.lobeMix = 0.3f;
    s.transmissionTintColor = Color(0.9f, 0.5f, 0.4f);
    return s;
}

// Tools/SubsurfaceProfileGolden make_atlas_golden.py wide_profile과 같은 값이다(G DMFP가 인코딩
// 상한 500 mm에서 잘리고, 가장 큰 MFP 채널 R과 가장 큰 DMFP 채널 G가 다르다).
material::SubsurfaceProfileSettings WideProfile() noexcept {
    material::SubsurfaceProfileSettings s;
    s.surfaceAlbedo = Color(0.2f, 0.95f, 0.6f);
    s.meanFreePathColor = Color(1.0f, 0.5f, 0.05f);
    s.meanFreePathDistance = 20.0f;
    s.worldUnitScale = 0.05f;
    s.tint = Color(1.0f, 0.6f, 0.2f);
    s.boundaryColorBleed = Color(0.5f, 0.25f, 1.0f);
    s.implementation = material::SubsurfaceImplementation::Burley;
    s.extinctionScale = 0.5f;
    s.normalScale = 0.05f;
    s.distanceScale = 4.0f;
    s.scatteringDistribution = -0.4f;
    s.ior = 1.33f;
    s.roughness0 = 1.9f;
    s.roughness1 = 0.2f;
    s.lobeMix = 0.6f;
    s.transmissionTintColor = Color(0.3f, 1.0f, 0.7f);
    return s;
}

bool NearBoundary(Span<const uint16> list, usize index) noexcept {
    for (const uint16 value : list) {
        if (value != NoNearBoundary && value == index) {
            return true;
        }
    }

    return false;
}

// 행이 golden과 같은지 본다. 경계 칸은 ±1, 나머지는 bit. 다른 칸 수를 돌려준다.
usize CountMismatches(const material::SubsurfaceProfileSettings& settings,
                      SubsurfaceSamplingChannel channel, Span<const uint16> expected,
                      Span<const uint16> nearBoundary) noexcept {
    uint16 row[render::SubsurfaceAtlasRowValues] = {};
    auto built =
        render::BuildSubsurfaceProfileRow(settings, channel, SubsurfaceAtlasEncoding::Unorm16, row);
    if (!built || built.Value() != 0) {
        return render::SubsurfaceAtlasRowValues;
    }

    usize mismatches = 0;
    for (usize index = 0; index < render::SubsurfaceAtlasRowValues; ++index) {
        const int32 difference =
            static_cast<int32>(row[index]) - static_cast<int32>(expected[index]);
        const int32 allowed = NearBoundary(nearBoundary, index) ? 1 : 0;
        if (difference > allowed || difference < -allowed) {
            ++mismatches;
        }
    }

    return mismatches;
}

TEST(SubsurfaceProfileAtlas_GoldenRows) {
    static_assert(sizeof(golden::DefaultSkinChannel0) / sizeof(uint16) ==
                  render::SubsurfaceAtlasRowValues);
    const material::SubsurfaceProfileSettings skin = material::DefaultSkinSubsurfaceProfile();
    const material::SubsurfaceProfileSettings scaled = ScaledProfile();
    const material::SubsurfaceProfileSettings wide = WideProfile();
    const auto byDmfp = SubsurfaceSamplingChannel::MaxDiffuseMeanFreePath;
    const auto byMfp = SubsurfaceSamplingChannel::MaxMeanFreePath;
    CHECK(CountMismatches(skin, byDmfp, golden::DefaultSkinChannel0,
                          golden::DefaultSkinChannel0NearBoundary) == 0);
    CHECK(CountMismatches(skin, byMfp, golden::DefaultSkinChannel1,
                          golden::DefaultSkinChannel1NearBoundary) == 0);
    CHECK(CountMismatches(scaled, byDmfp, golden::ScaledChannel0,
                          golden::ScaledChannel0NearBoundary) == 0);
    CHECK(CountMismatches(scaled, byMfp, golden::ScaledChannel1,
                          golden::ScaledChannel1NearBoundary) == 0);
    CHECK(CountMismatches(wide, byDmfp, golden::WideChannel0, golden::WideChannel0NearBoundary) ==
          0);
    CHECK(CountMismatches(wide, byMfp, golden::WideChannel1, golden::WideChannel1NearBoundary) ==
          0);
}

// 표본 채널은 표면 albedo·DMFP 열의 a만 바꾼다(Wide: MFP 최대 R, DMFP 최대 G — G는 500 mm로
// 잘려 65535). 커널·투과는 RGB DMFP 전체를 쓰므로 같다.
TEST(SubsurfaceProfileAtlas_SamplingChannel) {
    uint16 byDmfp[render::SubsurfaceAtlasRowValues] = {};
    uint16 byMfp[render::SubsurfaceAtlasRowValues] = {};
    const material::SubsurfaceProfileSettings wide = WideProfile();
    REQUIRE(render::BuildSubsurfaceProfileRow(wide,
                                              SubsurfaceSamplingChannel::MaxDiffuseMeanFreePath,
                                              SubsurfaceAtlasEncoding::Unorm16, byDmfp));
    REQUIRE(render::BuildSubsurfaceProfileRow(wide, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                              SubsurfaceAtlasEncoding::Unorm16, byMfp));
    for (usize index = 0; index < render::SubsurfaceAtlasRowValues; ++index) {
        if (index == WideAlbedoAlpha || index == WideDmfpAlpha) {
            continue;
        }

        CHECK(byDmfp[index] == byMfp[index]);
    }

    const usize albedoColumn = render::SubsurfaceSurfaceAlbedoColumn * 4;
    const usize dmfpColumn = render::SubsurfaceDiffuseMeanFreePathColumn * 4;
    CHECK(byDmfp[WideAlbedoAlpha] == byDmfp[albedoColumn + 1]);
    CHECK(byMfp[WideAlbedoAlpha] == byMfp[albedoColumn + 0]);
    CHECK(byDmfp[WideDmfpAlpha] == byDmfp[dmfpColumn + 1]);
    CHECK(byDmfp[WideDmfpAlpha] == 65535);
    CHECK(byMfp[WideDmfpAlpha] == byMfp[dmfpColumn + 0]);
    CHECK(byMfp[WideDmfpAlpha] < 65535);
}

// Float16 갈래는 같은 uint16 × 1/65535의 half(RTNE)다. Python numpy float16이 만든 확인 칸과 이
// 변환이 같고, 구현의 Float16 행은 칸마다 Unorm 행의 그 변환이다.
TEST(SubsurfaceProfileAtlas_Float16Path) {
    for (const auto& pick : golden::ScaledChannel1Half) {
        const float value =
            static_cast<float>(golden::ScaledChannel1[pick[0]]) * Float16FromUnormScale;
        CHECK(platform::PlatformMath::FloatToHalf(value) == pick[1]);
    }

    // half subnormal 칸(양자화 값 1–3 — 2^-14 아래)도 RTNE가 같다.
    for (const auto& pick : golden::DefaultSkinChannel1HalfSubnormal) {
        const float value =
            static_cast<float>(golden::DefaultSkinChannel1[pick[0]]) * Float16FromUnormScale;
        CHECK(platform::PlatformMath::FloatToHalf(value) == pick[1]);
    }

    const material::SubsurfaceProfileSettings scaled = ScaledProfile();
    uint16 unorm[render::SubsurfaceAtlasRowValues] = {};
    uint16 half[render::SubsurfaceAtlasRowValues] = {};
    REQUIRE(render::BuildSubsurfaceProfileRow(scaled, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                              SubsurfaceAtlasEncoding::Unorm16, unorm));
    REQUIRE(render::BuildSubsurfaceProfileRow(scaled, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                              SubsurfaceAtlasEncoding::Float16, half));
    for (usize index = 0; index < render::SubsurfaceAtlasRowValues; ++index) {
        const float value = static_cast<float>(unorm[index]) * Float16FromUnormScale;
        CHECK(half[index] == platform::PlatformMath::FloatToHalf(value));
    }
}

// [0, 1] 밖 값은 양자화 전에 자르고 그 수를 돌려준다(UE는 정의 안 된 float→uint16 변환 — 차이).
// 경계 번짐 r·g, LobeMix, NormalScale 넷이다(거칠기 열은 UE도 자른다 — 세지 않는다). 열 배치가
// 그대로인지 함께 본다.
TEST(SubsurfaceProfileAtlas_ClampsOutOfRange) {
    material::SubsurfaceProfileSettings settings = ScaledProfile();
    settings.boundaryColorBleed = LinearColor(2.0f, -1.0f, 0.5f, 1.0f);
    settings.lobeMix = 1.5f;
    settings.normalScale = 3.0f;
    uint16 row[render::SubsurfaceAtlasRowValues] = {};
    auto built =
        render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                          SubsurfaceAtlasEncoding::Unorm16, row);
    REQUIRE(built);
    CHECK(built.Value() == 4);
    const usize bleed = render::SubsurfaceBoundaryColorBleedColumn * 4;
    CHECK(row[bleed + 0] == 65535);
    CHECK(row[bleed + 1] == 0);
    CHECK(row[bleed + 2] == 32767);
    CHECK(row[bleed + 3] == render::SubsurfaceTypeSeparable * 65535);
    CHECK(row[render::SubsurfaceDualSpecularColumn * 4 + 2] == 65535);
    CHECK(row[render::SubsurfaceTransmissionColumn * 4 + 1] == 65535);
    // 투과 profile 마지막 칸은 0이다.
    const usize last = (render::SubsurfaceTransmissionProfileColumn +
                        render::SubsurfaceTransmissionProfileSize - 1) *
                       4;
    for (usize component = 0; component < 4; ++component) {
        CHECK(row[last + component] == 0);
    }
}

// UE 설정 범위 안(MFP 거리·world 단위 배율 ClampMax 50)에서도 커널 a 열은 1을 넘을 수 있다(최대
// DMFP(cm) × world 단위 배율 > 51.2). 바깥 표본의 a가 65535로 포화하고 자른 수가 0보다 크다.
TEST(SubsurfaceProfileAtlas_KernelRadiusSaturates) {
    material::SubsurfaceProfileSettings settings;
    settings.surfaceAlbedo = LinearColor(0.95f, 0.95f, 0.95f, 1.0f);
    settings.meanFreePathColor = LinearColor(1.0f, 1.0f, 1.0f, 1.0f);
    settings.meanFreePathDistance = 50.0f;
    settings.worldUnitScale = 1.1f;
    uint16 row[render::SubsurfaceAtlasRowValues] = {};
    auto built =
        render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                          SubsurfaceAtlasEncoding::Unorm16, row);
    REQUIRE(built);
    CHECK(built.Value() > 0);
    uint32 saturated = 0;
    for (uint32 column = render::SubsurfaceKernel0Column;
         column < render::SubsurfaceKernel0Column + render::SubsurfaceKernelTotalSize; ++column) {
        saturated += row[column * 4 + 3] == 65535 ? 1u : 0u;
    }

    CHECK(saturated > 0);
    CHECK(saturated <= built.Value());

    // 같은 profile을 world 단위 배율 0.01로 줄이면 포화가 없다.
    settings.worldUnitScale = 0.01f;
    auto small =
        render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                          SubsurfaceAtlasEncoding::Unorm16, row);
    REQUIRE(small);
    CHECK(small.Value() == 0);
}

// MFP 거리 0(UE ClampMin 0.1을 코드로 우회)은 커널 정규화가 0/0이다. NaN은 0으로 자르고 세며 정의
// 안 된 변환이 없다.
TEST(SubsurfaceProfileAtlas_NaNBecomesZero) {
    material::SubsurfaceProfileSettings settings;
    settings.meanFreePathDistance = 0.0f;
    uint16 row[render::SubsurfaceAtlasRowValues] = {};
    auto built =
        render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                          SubsurfaceAtlasEncoding::Unorm16, row);
    REQUIRE(built);
    CHECK(built.Value() > 0);
    // 커널 중심 RGB는 정규화 결과(NaN → 0 또는 1)라 0·65535 둘 중 하나다.
    const usize center = render::SubsurfaceKernel0Column * 4;
    for (usize component = 0; component < 3; ++component) {
        CHECK((row[center + component] == 0 || row[center + component] == 65535));
    }
}

TEST(SubsurfaceProfileAtlas_RejectsWrongSize) {
    uint16 row[render::SubsurfaceAtlasRowValues + 1] = {};
    row[0] = 7;
    const material::SubsurfaceProfileSettings settings;
    CHECK(render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                            SubsurfaceAtlasEncoding::Unorm16, row)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(render::BuildSubsurfaceProfileRow(settings, SubsurfaceSamplingChannel::MaxMeanFreePath,
                                            SubsurfaceAtlasEncoding::Unorm16,
                                            Span<uint16>(row, render::SubsurfaceAtlasRowValues - 1))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(row[0] == 7);
}

} // namespace subsurface_profile_atlas_tests_file
