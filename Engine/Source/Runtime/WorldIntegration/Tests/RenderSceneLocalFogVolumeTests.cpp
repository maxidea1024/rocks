#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <TestSupport/Test.h>
#include <World/Environment/LocalFogVolumeComponent.generated.h>
#include <World/Environment/LocalFogVolumeComponent.h>

// 지역 안개 볼륨 전달 시험이다(Docs/Design/Renderer 40.5e절 LFV1): 광원 목록이 아니라 지역 안개
// 볼륨 목록으로 추가(위치·회전·반경·값), 값이 바뀌면 값 교체(거부되면 다음 packet에 다시), 빼면
// 제거다.
namespace rocks::test {

namespace render_scene_local_fog_volume_tests_file {

using namespace rocks::test::render_scene_test_support;

bool NearValue(double value, double expected, double tolerance = 1.0e-9) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

} // namespace render_scene_local_fog_volume_tests_file

using namespace render_scene_local_fog_volume_tests_file;

TEST(WorldIntegration_RenderSceneLocalFogVolumes) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle fog = rig.AddLight<LocalFogVolumeComponent>();
    REQUIRE(!fog.IsNull());
    REQUIRE(
        rig.world->With<LocalFogVolumeComponent>(fog, [](LocalFogVolumeComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(1000.0, 0.0, 200.0)).IsOk() &&
                   value.SetRelativeScale(Vec3d(2.0, 1.0, 1.0)).IsOk() &&
                   value.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion())
                       .IsOk() &&
                   value.SetHeightFogOffset(-0.5f).IsOk() && value.SetFogPhaseG(0.4f).IsOk() &&
                   value.SetFogEmissive(LinearColor(0.1f, 0.2f, 0.3f)).IsOk();
        }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.lightAdds.IsEmpty() && added.reflectionCaptureAdds.IsEmpty());
    REQUIRE(added.localFogVolumeAdds.Size() == 1);
    const render::RenderLocalFogVolumeDesc& desc = added.localFogVolumeAdds[0].desc;
    CHECK(NearValue(desc.location.x, 1000.0) && NearValue(desc.location.z, 200.0));
    CHECK(NearValue(desc.radius, 1000.0));
    // yaw 90°면 볼륨 X축이 world +Y다.
    const Vec3d axisX = desc.rotation.RotateVector(Vec3d::UnitX());
    CHECK(NearValue(axisX.y, 1.0, 1.0e-9));
    CHECK(desc.heightFogOffset == -0.5f && desc.fogPhaseG == 0.4f && desc.fogEmissive.z == 0.3f);
    CHECK(desc.radialFogExtinction == 1.0f && desc.heightFogFalloff == 1000.0f && desc.visible);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.localFogVolumeAdds.IsEmpty() &&
          frame.packets[0].changes.localFogVolumeUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 값이 바뀌면 값 교체다(거부되면 다음 packet에 다시).
    REQUIRE(
        rig.world->With<LocalFogVolumeComponent>(fog, [](LocalFogVolumeComponent& value) noexcept {
            return value.SetRadialFogExtinction(0.5f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.localFogVolumeUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.localFogVolumeUpdates[0].desc.radialFogExtinction == 0.5f);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.localFogVolumeUpdates.Size() == 1);
    rig.connection->Commit(true);

    // 빼면 지역 안개 볼륨 제거다(광원 제거 목록이 아니다).
    REQUIRE(rig.world->DestroyComponent(fog));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.localFogVolumeRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.localFogVolumeRemoves.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace rocks::test
