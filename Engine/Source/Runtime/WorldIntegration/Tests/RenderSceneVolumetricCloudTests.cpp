#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>

// 볼륨 구름 전달 시험이다(Docs/Design/Renderer 44.5a절 VC1): 장면 단일 값으로 보내고(km 그대로,
// 지면 albedo sRGB → 선형), 값이 바뀌면 다시(거부되면 다음 packet에 다시), 가장 최근 구름을 쓰며
// 숨기거나 빼면 앞 구름으로, 모두 없으면 끈다.
namespace rocks::test {

namespace render_scene_volumetric_cloud_tests_file {

using namespace rocks::test::render_scene_test_support;

bool NearCloud(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

} // namespace render_scene_volumetric_cloud_tests_file

using namespace render_scene_volumetric_cloud_tests_file;

TEST(WorldIntegration_RenderSceneVolumetricCloud) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle first = rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(rig.world->With<VolumetricCloudComponent>(
        first, [](VolumetricCloudComponent& value) noexcept {
            return value.SetLayerBottomAltitude(2.0f).IsOk() &&
                   value
                       .SetTracingMaxDistanceMode(
                           VolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView)
                       .IsOk() &&
                   value.SetSkyLightCloudBottomOcclusion(0.25f).IsOk();
        }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.lightAdds.IsEmpty() && added.localFogVolumeAdds.IsEmpty());
    REQUIRE(added.volumetricCloudChanged);
    const render::RenderVolumetricCloudDesc& desc = added.volumetricCloud;
    CHECK(desc.present);
    CHECK(desc.layerBottomAltitudeKm == 2.0f && desc.layerHeightKm == 10.0f);
    CHECK(desc.tracingStartMaxDistanceKm == 350.0f && desc.tracingMaxDistanceKm == 50.0f);
    CHECK(desc.tracingMaxDistanceMode ==
          render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView);
    CHECK(desc.planetRadiusKm == 6360.0f && desc.skyLightCloudBottomOcclusion == 0.25f);
    // 지면 albedo는 sRGB 170 → 선형이다(UE FLinearColor(FColor) — ≈ 0.402).
    CHECK(NearCloud(desc.groundAlbedo.x, LinearColor::FromSRGB(Color(170, 170, 170, 255)).r));
    CHECK(desc.groundAlbedo.x > 0.39 && desc.groundAlbedo.x < 0.41);
    CHECK(desc.material.IsNull());
    CHECK(desc.stopTracingTransmittanceThreshold == 0.005f && desc.renderInMainPass);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.volumetricCloudChanged);
    rig.connection->Commit(true);

    // 값이 바뀌면 다시 보낸다(거부되면 다음 packet에 다시).
    REQUIRE(rig.world->With<VolumetricCloudComponent>(
        first, [](VolumetricCloudComponent& value) noexcept {
            return value.SetLayerHeight(4.0f).IsOk() &&
                   value.SetWindVelocity(Vec3d(-9000.0, 0.0, 0.0)).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.layerHeightKm == 4.0f);
    CHECK(frame.packets[0].changes.volumetricCloud.windVelocity == Vec3d(-9000.0, 0.0, 0.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.layerHeightKm == 4.0f);
    rig.connection->Commit(true);

    // 둘째 구름이 들어오면 그것을 쓴다(UE VolumetricCloudStack.Last() — 가장 최근 것).
    const ObjectHandle second = rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!second.IsNull());
    REQUIRE(rig.world->With<VolumetricCloudComponent>(
        second, [](VolumetricCloudComponent& value) noexcept {
            return value.SetPlanetRadius(1000.0f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.planetRadiusKm == 1000.0f);
    rig.connection->Commit(true);

    // 둘째를 숨기면 장면에서 빠져 첫 것으로 돌아간다.
    REQUIRE(rig.world->With<VolumetricCloudComponent>(
        second, [](VolumetricCloudComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.present);
    CHECK(frame.packets[0].changes.volumetricCloud.planetRadiusKm == 6360.0f);
    rig.connection->Commit(true);

    // 다시 보이면 가장 최근에 들어온 것이라 둘째를 쓴다.
    REQUIRE(rig.world->With<VolumetricCloudComponent>(
        second, [](VolumetricCloudComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.planetRadiusKm == 1000.0f);
    rig.connection->Commit(true);

    // 모두 빼면 끈다.
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(frame.packets[0].changes.volumetricCloud.layerHeightKm == 4.0f);
    rig.connection->Commit(true);
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.volumetricCloudChanged);
    CHECK(!frame.packets[0].changes.volumetricCloud.present);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.volumetricCloudChanged);
    rig.connection->Commit(true);
}

} // namespace rocks::test
