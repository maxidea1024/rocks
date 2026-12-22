#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

// HV7a 시험이다(Docs/Design/Renderer 47.5f절): preshading CVar 기본값·대입, 덮어쓴 볼륨
// 해상도(성분별· [1, 1024]), 조명 캐시 해상도가 덮어쓰기를 읽음, 굽기 해상도 방식 0·1·2(d =
// int(2^(lod + bias)), 음수 bias → d = 1 하한), 구운 텍스처 형식 테이블, 표본 자르기(HV2 정정 —
// 소멸·발광 [0, 65000], albedo [0, 1], CPU 참조 적분이 자른 매질과 같다).
namespace rocks::test {

namespace heterogeneous_volume_preshading_tests_file {

using render::HeterogeneousVolumeLod;
using render::HeterogeneousVolumeReferenceMedium;
using render::HeterogeneousVolumeSettings;
using render::RenderHeterogeneousVolumeDesc;

bool PreshadingNear(double actual, double expected, double tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

bool SameVec3(const Vec3& a, const Vec3& b) noexcept {
    return PreshadingNear(a.x, b.x, 1.0e-6 * (1.0 + math::Abs(b.x))) &&
           PreshadingNear(a.y, b.y, 1.0e-6 * (1.0 + math::Abs(b.y))) &&
           PreshadingNear(a.z, b.z, 1.0e-6 * (1.0 + math::Abs(b.z)));
}

// 반 크기 extent인 box를 −z 쪽에서 +z로 가로지르는 광선의 CPU 참조 적분이다(jitter 0, 자기
// 그림자 기본).
render::HeterogeneousVolumeReferenceResult
Evaluate(const HeterogeneousVolumeReferenceMedium& medium, float extent) noexcept {
    const Vec3 origin(0.0f, 0.0f, -10.0f * extent);
    const Vec3 direction(0.0f, 0.0f, 1.0f);
    const Vec3 boundsOrigin(0.0f, 0.0f, 0.0f);
    const Vec3 boundsExtent(extent, extent, extent);
    const auto hit =
        render::IntersectHeterogeneousVolumeBox(origin, direction, boundsOrigin, boundsExtent);
    const auto steps =
        render::HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, extent / 16.0f, boundsExtent, 512);
    return render::EvaluateHeterogeneousVolumeBox(origin, direction, boundsOrigin, boundsExtent,
                                                  medium, steps, 0.0f,
                                                  render::HeterogeneousVolumeReferenceShadow{});
}

} // namespace heterogeneous_volume_preshading_tests_file

using namespace heterogeneous_volume_preshading_tests_file;

// 설정: CVar 기본값(UE와 같다)과 대입이 HeterogeneousVolumeSettingsFromCVars로 온다.
TEST(Renderer_HeterogeneousVolumePreshading) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(!volume.preshading && volume.preshadingClod == 1 &&
              volume.preshadingPixelFormat == 2);
        CHECK(volume.volumeResolutionOverride.x == 0 && volume.volumeResolutionOverride.y == 0 &&
              volume.volumeResolutionOverride.z == 0);
    }

    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.heterogeneous_volumes.preshading", "1"},
            {"render.heterogeneous_volumes.preshading.clod", "2"},
            {"render.heterogeneous_volumes.preshading.pixel_format", "0"},
            {"render.heterogeneous_volumes.volume_resolution.x", "32"},
            {"render.heterogeneous_volumes.volume_resolution.y", "0"},
            {"render.heterogeneous_volumes.volume_resolution.z", "2048"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const HeterogeneousVolumeSettings volume = render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(volume.preshading && volume.preshadingClod == 2 && volume.preshadingPixelFormat == 0);
        CHECK(volume.volumeResolutionOverride.x == 32 && volume.volumeResolutionOverride.y == 0 &&
              volume.volumeResolutionOverride.z == 2048);
    }

    // 덮어쓰기는 성분마다(0 이하는 볼륨 값)이고 결과는 축마다 [1, 1024]다.
    HeterogeneousVolumeSettings settings;
    RenderHeterogeneousVolumeDesc desc;
    desc.voxelResolution = IntVec3(128, 96, 64);
    const IntVec3 plain = render::HeterogeneousVolumeResolution(desc, settings);
    CHECK(plain.x == 128 && plain.y == 96 && plain.z == 64);
    settings.volumeResolutionOverride = IntVec3(0, 2048, -5);
    const IntVec3 overridden = render::HeterogeneousVolumeResolution(desc, settings);
    CHECK(overridden.x == 128 && overridden.y == 1024 && overridden.z == 64);
    desc.voxelResolution = IntVec3(0, 5000, 7);
    settings.volumeResolutionOverride = IntVec3(0, 0, 0);
    const IntVec3 clamped = render::HeterogeneousVolumeResolution(desc, settings);
    CHECK(clamped.x == 1 && clamped.y == 1024 && clamped.z == 7);

    // 조명 캐시 해상도(live 포함)가 덮어쓰기를 읽는다(UE GetLightingCacheResolution →
    // GetVolumeResolution): 128³, 계수 2, 덮어쓰기 x = 32 → (16, 64, 64).
    desc.voxelResolution = IntVec3(128, 128, 128);
    desc.lightingDownsampleFactor = 2.0f;
    settings.volumeResolutionOverride = IntVec3(32, 0, 0);
    const IntVec3 cache = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(cache.x == 16 && cache.y == 64 && cache.z == 64);

    // 굽기 해상도: 방식 1은 d = int(2^(lod + bias))로 정수 나눗셈한다(2^1.5 = 2.83 → 2).
    settings.volumeResolutionOverride = IntVec3(0, 0, 0);
    settings.preshadingClod = 1;
    const IntVec3 lod = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{1.5f, 0.0f});
    CHECK(lod.x == 64 && lod.y == 64 && lod.z == 64);
    // lod + bias = 1 + 1 → d = 4.
    const IntVec3 biased = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{1.0f, 1.0f});
    CHECK(biased.x == 32 && biased.y == 32 && biased.z == 32);
    // 음수 bias면 2^(−1) = 0.5 → int 0이다. UE는 0으로 나누지만 Rocks는 d = 1 하한이다.
    const IntVec3 negative = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{0.0f, -1.0f});
    CHECK(negative.x == 128 && negative.y == 128 && negative.z == 128);
    // 결과 하한 1이다(3 ÷ 4 = 0 → 1).
    desc.voxelResolution = IntVec3(3, 128, 128);
    const IntVec3 floor = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{2.0f, 0.0f});
    CHECK(floor.x == 1 && floor.y == 32 && floor.z == 32);
    // 방식 2는 LOD를 넣은 조명 캐시 해상도다(계수 2 × 2^1 = 4 → 32).
    desc.voxelResolution = IntVec3(128, 128, 128);
    settings.preshadingClod = 2;
    const IntVec3 fromCache = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{1.0f, 3.0f});
    CHECK(fromCache.x == 32 && fromCache.y == 32 && fromCache.z == 32);
    // 그 밖 값은 볼륨 해상도(덮어쓰기 포함)다.
    settings.preshadingClod = 0;
    settings.volumeResolutionOverride = IntVec3(0, 0, 16);
    const IntVec3 volume = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{3.0f, 0.0f});
    CHECK(volume.x == 128 && volume.y == 128 && volume.z == 16);
    settings.preshadingClod = 7;
    const IntVec3 other = render::HeterogeneousVolumePreshadingResolution(
        desc, settings, HeterogeneousVolumeLod{3.0f, 0.0f});
    CHECK(other.x == 128 && other.y == 128 && other.z == 16);

    // 형식 테이블: 0 R16Float, 1·2 R11G11B10Float, 3 RGBA16Float, 그 밖 R11G11B10Float다.
    const auto format = [&](int32 value) noexcept {
        settings.preshadingPixelFormat = value;
        return render::HeterogeneousVolumePreshadingFormat(settings);
    };
    CHECK(format(0) == graphics::PixelFormat::R16Float);
    CHECK(format(1) == graphics::PixelFormat::RG11B10Ufloat);
    CHECK(format(2) == graphics::PixelFormat::RG11B10Ufloat);
    CHECK(format(3) == graphics::PixelFormat::RGBA16Float);
    CHECK(format(4) == graphics::PixelFormat::RG11B10Ufloat);
    CHECK(format(-1) == graphics::PixelFormat::RG11B10Ufloat);
}

// 표본 자르기(47.5f절 HV2 정정 — UE LiveShadingUtils.ush:36–74)다.
TEST(Renderer_HeterogeneousVolumeSampleClamp) {
    HeterogeneousVolumeReferenceMedium medium;
    medium.extinction = Vec3(-1.0f, 0.5f, 1.0e6f);
    medium.emission = Vec3(70000.0f, -3.0f, 2.0f);
    medium.albedo = Vec3(2.0f, 0.5f, -1.0f);
    const HeterogeneousVolumeReferenceMedium clamped =
        render::HeterogeneousVolumeClampSample(medium);
    CHECK(SameVec3(clamped.extinction, Vec3(0.0f, 0.5f, render::HeterogeneousVolumeSampleMax)));
    CHECK(SameVec3(clamped.emission, Vec3(render::HeterogeneousVolumeSampleMax, 0.0f, 2.0f)));
    CHECK(SameVec3(clamped.albedo, Vec3(1.0f, 0.5f, 0.0f)));
    // 광원·그림자 칸은 그대로다.
    CHECK(SameVec3(clamped.toLight, medium.toLight));
    CHECK(clamped.shadowTransmittance == medium.shadowTransmittance);

    // CPU 참조 적분은 자른 매질과 같은 값이다: albedo 3 → 1, 음수 발광 → 0.
    HeterogeneousVolumeReferenceMedium raw;
    raw.extinction = Vec3(0.05f, 0.05f, 0.05f);
    raw.emission = Vec3(-2.0f, 1.0f, 0.5f);
    raw.albedo = Vec3(3.0f, 0.25f, 0.5f);
    raw.lightLuminance = Vec3(4.0f, 4.0f, 4.0f);
    raw.toLight = Vec3(0.0f, 0.0f, 1.0f);
    const auto unclamped = Evaluate(raw, 50.0f);
    const auto reference = Evaluate(render::HeterogeneousVolumeClampSample(raw), 50.0f);
    CHECK(unclamped.steps == reference.steps && unclamped.steps > 0);
    CHECK(SameVec3(unclamped.radiance, reference.radiance));
    CHECK(SameVec3(unclamped.transmittance, reference.transmittance));
    // 음수 발광 R은 0이 되어 R 휘도에는 산란 몫(albedo 1)만 남는다.
    CHECK(reference.radiance.x > 0.0f);

    // 소멸 상한: 1e6과 65000은 같은 투과율(불투명 멈춤)이다.
    HeterogeneousVolumeReferenceMedium dense;
    dense.extinction = Vec3(1.0e6f, 1.0e6f, 1.0e6f);
    HeterogeneousVolumeReferenceMedium capped = dense;
    capped.extinction =
        Vec3(render::HeterogeneousVolumeSampleMax, render::HeterogeneousVolumeSampleMax,
             render::HeterogeneousVolumeSampleMax);
    const auto denseResult = Evaluate(dense, 50.0f);
    const auto cappedResult = Evaluate(capped, 50.0f);
    CHECK(denseResult.steps == cappedResult.steps);
    CHECK(SameVec3(denseResult.transmittance, cappedResult.transmittance));

    // 자기 그림자 행진도 자른 소멸을 쓴다.
    const Vec3 position(0.0f, 0.0f, 0.0f);
    const Vec3 toLight(0.0f, 0.0f, 1.0f);
    const Vec3 boundsOrigin(0.0f, 0.0f, 0.0f);
    const Vec3 boundsExtent(50.0f, 50.0f, 50.0f);
    const Vec3 negativeShadow = render::HeterogeneousVolumeReferenceShadowTransmittance(
        position, toLight, boundsOrigin, boundsExtent, Vec3(-1.0f, -1.0f, -1.0f),
        render::HeterogeneousVolumeReferenceShadow{});
    CHECK(SameVec3(negativeShadow, Vec3(1.0f, 1.0f, 1.0f)));
}

} // namespace rocks::test
