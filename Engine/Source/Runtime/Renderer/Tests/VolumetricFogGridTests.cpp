#include <Core/Math/MathUtility.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/VolumetricFogGrid.h>
#include <TestSupport/Test.h>

// 볼륨 안개 froxel 격자·데이터 시험이다(Docs/Design/Renderer 40.5a절 VF1).
namespace rocks::test::volumetric_fog_grid_tests_file {

constexpr double GridTolerance = 1.0e-6;

// 1920×1080, 16 px → 120×68×64(UE 예)다. 3D 상한을 넘으면 pixel 크기를 키운다.
TEST(VolumetricFog_GridSize) {
    const IntVec3 grid = render::VolumetricFogGridSize(IntVec2(1920, 1080), 16, 64,
                                                       render::VolumetricFogMaxGridDimension);
    CHECK(grid.x == 120 && grid.y == 68 && grid.z == 64);
    // 상한 100: 1920/16 = 120 > 100 → pixel 20(96×54).
    CHECK(render::VolumetricFogEffectivePixelSize(IntVec2(1920, 1080), 16, 100) == 20);
    const IntVec3 clamped = render::VolumetricFogGridSize(IntVec2(1920, 1080), 16, 64, 100);
    CHECK(clamped.x == 96 && clamped.y == 54);
    const IntVec3 empty = render::VolumetricFogGridSize(IntVec2(1920, 1080), 0, 64, 100);
    CHECK(empty.x == 0 && empty.z == 0);
}

// Z 분포: 근평면(near + 9.5)은 slice 0, 원평면은 slice Z, 왕복이 같다.
TEST(VolumetricFog_DepthDistribution) {
    const double nearPlane = 10.0;
    const double farPlane = 6000.0;
    const Vec3d params = render::VolumetricFogGridZParams(nearPlane, farPlane, 64, 32.0);
    CHECK(math::Abs(render::VolumetricFogZSliceFromDepth(
              nearPlane + render::VolumetricFogNearOffset, params)) <= GridTolerance);
    CHECK(math::Abs(render::VolumetricFogZSliceFromDepth(farPlane, params) - 64.0) <= 1.0e-4);
    const double slices[] = {0.5, 10.0, 31.25, 63.0};
    for (const double slice : slices) {
        const double depth = render::VolumetricFogDepthFromZSlice(slice, params);
        CHECK(math::Abs(render::VolumetricFogZSliceFromDepth(depth, params) - slice) <= 1.0e-6);
    }

    // 원평면이 근평면보다 가까우면 near + 1로 본다(0 나누기 없음).
    const Vec3d degenerate = render::VolumetricFogGridZParams(10.0, 5.0, 64, 32.0);
    CHECK(math::IsFinite(degenerate.x) && math::IsFinite(degenerate.y));
}

// supersample 수는 1·4·8·16으로 맞추고, 설정 기본값은 품질 묶음
// quality.shadow의 기본 등급과 UE r.VolumetricFog.* 기본이다.
TEST(VolumetricFog_SupersampleSnapAndDefaults) {
    CHECK(render::SnapVolumetricFogSupersampleCount(1) == 1);
    CHECK(render::SnapVolumetricFogSupersampleCount(2) == 4);
    CHECK(render::SnapVolumetricFogSupersampleCount(5) == 8);
    CHECK(render::SnapVolumetricFogSupersampleCount(9) == 16);
    CHECK(render::SnapVolumetricFogSupersampleCount(40) == 16);
    const render::VolumetricFogSettings settings;
    CHECK(settings.enabled && settings.gridPixelSize == 8 && settings.gridSizeZ == 128);
    CHECK(settings.depthDistributionScale == 32.0f && settings.historyWeight == 0.9f);
    CHECK(settings.historyMissSupersampleCount == 4 && settings.temporalReprojection &&
          settings.jitter && settings.emissive && settings.conservativeDepth);
}

// 광원 데이터 칸 10은 볼륨 산란 배율이고, 볼륨 그림자는 칸 5 표지 bit 2다.
TEST(VolumetricFog_LightDataSlot) {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Point;
    desc.volumetricScatteringIntensity = 2.5f;
    desc.castVolumetricShadow = true;
    shader::ShaderFloat4 packed[render::ForwardLightFloat4Count];
    render::PackForwardLightData(desc, Vec3d(), packed);
    CHECK(render::ForwardLightFloat4Count == 11);
    CHECK(packed[10].x == 2.5f);
    // HV 그림자 기록 위치는 없음(−1)이 기본이다(47.5e절 HV6a).
    CHECK(packed[10].y == render::ForwardLightNoHeterogeneousVolumeShadow);
    const uint32 flags = static_cast<uint32>(packed[5].z);
    CHECK((flags & render::ForwardLightFlagVolumetricShadow) != 0);
    CHECK((flags & render::ForwardLightFlagShadows) == 0);
    desc.castVolumetricShadow = false;
    render::PackForwardLightData(desc, Vec3d(), packed);
    CHECK((static_cast<uint32>(packed[5].z) & render::ForwardLightFlagVolumetricShadow) == 0);
}

} // namespace rocks::test::volumetric_fog_grid_tests_file
