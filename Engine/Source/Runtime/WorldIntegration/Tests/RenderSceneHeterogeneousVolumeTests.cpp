#include "RenderSceneTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>

// 이종 볼륨 전달 시험이다(Docs/Design/Renderer 47.5a절 HV1): 광원 목록이 아니라 이종 볼륨 목록으로
// 추가(행렬·local bounds·해상도·최소 voxel·계수), 이동은 값 교체(거부되면 다음 packet에 다시),
// 속성이 바뀌면 다시 만들기(제거 + 추가), 머티리얼이 올라오는 동안 미루기, 숨기거나 빼면 제거다.
namespace rocks::test {

namespace render_scene_heterogeneous_volume_tests_file {

using namespace rocks::test::render_scene_test_support;

bool NearVolume(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

} // namespace render_scene_heterogeneous_volume_tests_file

using namespace render_scene_heterogeneous_volume_tests_file;

TEST(WorldIntegration_RenderSceneHeterogeneousVolumes) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle volume = rig.AddLight<HeterogeneousVolumeComponent>();
    REQUIRE(!volume.IsNull());
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)).IsOk() &&
                   value.SetRelativeScale(Vec3d(2.0, 3.0, 4.0)).IsOk() &&
                   value.SetVolumeResolution(IntVec3(64, 32, 16)).IsOk() &&
                   value.SetStepFactor(0.5f).IsOk();
        }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.lightAdds.IsEmpty() && added.localFogVolumeAdds.IsEmpty());
    REQUIRE(added.heterogeneousVolumeAdds.Size() == 1);
    const render::RenderHeterogeneousVolumeDesc& desc = added.heterogeneousVolumeAdds[0].desc;
    CHECK(NearVolume(desc.localToWorld.m[12], 100.0) && NearVolume(desc.localToWorld.m[0], 2.0));
    CHECK(NearVolume(desc.instanceToLocal.m[0], 1.0) &&
          NearVolume(desc.instanceToLocal.m[12], 0.0));
    // local bounds = 해상도 ÷ 2, pivot이 아니면 중심도 반 크기다.
    CHECK(desc.localBoundsExtent.x == 32.0f && desc.localBoundsExtent.y == 16.0f &&
          desc.localBoundsExtent.z == 8.0f);
    CHECK(desc.localBoundsOrigin.x == 32.0f && desc.localBoundsOrigin.z == 8.0f);
    CHECK(desc.voxelResolution == IntVec3(64, 32, 16));
    // 최소 voxel = min(2 × world 반 크기 ÷ 해상도) = min(2·64/64, 2·48/32, 2·32/16) = 2.
    CHECK(NearVolume(desc.minimumVoxelSize, 2.0));
    CHECK(desc.stepFactor == 0.5f && desc.shadowStepFactor == 2.0f);
    CHECK(desc.shadowBiasFactor == 0.5f && desc.lightingDownsampleFactor == 2.0f);
    CHECK(desc.lightingChannels == 1u && desc.visible && !desc.holdout);
    CHECK(desc.material.IsNull() && added.pendingLoads == 0);
    CHECK(desc.sparseVolumeTextureFrame == 0);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.IsEmpty() &&
          frame.packets[0].changes.heterogeneousVolumeUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 옮기면 값 교체다(거부되면 다음 packet에 다시).
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(200.0, 0.0, 0.0)).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.IsEmpty());
    CHECK(NearVolume(frame.packets[0].changes.heterogeneousVolumeUpdates[0].desc.localToWorld.m[12],
                     200.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeUpdates.Size() == 1);
    rig.connection->Commit(true);

    // SVT 프레임은 0 쪽 버림 정수로 가고 정수가 바뀔 때만 값 교체다(47.5g절 2).
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume,
        [](HeterogeneousVolumeComponent& value) noexcept { return value.SetFrame(2.7f).IsOk(); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.IsEmpty());
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeUpdates[0].desc.sparseVolumeTextureFrame ==
          2);
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume,
        [](HeterogeneousVolumeComponent& value) noexcept { return value.SetFrame(2.9f).IsOk(); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeUpdates.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetFrame(3.0e9f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeUpdates[0].desc.sparseVolumeTextureFrame ==
          -1);
    rig.connection->Commit(true);

    // custom primitive data는 값 교체로 간다(58.7절).
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetCustomPrimitiveDataFloat(2, 0.75f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.IsEmpty());
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeUpdates.Size() == 1);
    const float (&custom)[render::RenderMaxCustomPrimitiveData] =
        frame.packets[0].changes.heterogeneousVolumeUpdates[0].desc.customPrimitiveData;
    CHECK(custom[1] == 0.0f && custom[2] == 0.75f && custom[3] == 0.0f);
    rig.connection->Commit(true);

    // 속성이 바뀌면 다시 만든다(UE MarkRenderStateDirty — 제거 + 추가).
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept {
            return value.SetShadowBiasFactor(0.25f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.Size() == 1);
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeAdds.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds[0].desc.shadowBiasFactor == 0.25f);
    rig.connection->Commit(true);

    // 머티리얼이 올라오는 동안 미루고(적재 중으로 센다), Ready면 렌더러 id를 싣는다.
    FakeResources::Entry& material = rig.resources.Ensure(LightFunctionAsset);
    REQUIRE(IsTrue(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [&rig](HeterogeneousVolumeComponent& value) noexcept {
            SoftObjectRef<Object> reference(rig.allocator);
            return reference.TryAssign(LightFunctionAsset, {}).IsOk() &&
                   value.SetMaterial(reference).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.IsEmpty());
    CHECK(frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);
    material.state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.heterogeneousVolumeAdds.Size() == 1);
    CHECK(!frame.packets[0].changes.heterogeneousVolumeAdds[0].desc.material.IsNull());
    CHECK(frame.packets[0].changes.pendingLoads == 0);
    rig.connection->Commit(true);

    // 숨기면 장면에서 빠지고, 다시 보이면 추가다.
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept { value.SetVisibility(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<HeterogeneousVolumeComponent>(
        volume, [](HeterogeneousVolumeComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeAdds.Size() == 1);
    rig.connection->Commit(true);

    // 빼면 이종 볼륨 제거다(광원 제거 목록이 아니다).
    REQUIRE(rig.world->DestroyComponent(volume));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.heterogeneousVolumeRemoves.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace rocks::test
