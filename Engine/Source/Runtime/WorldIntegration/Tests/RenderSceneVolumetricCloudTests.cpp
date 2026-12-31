#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <World/Environment/VolumetricCloudComponent.generated.h>
#include <World/Environment/VolumetricCloudComponent.h>

// 볼륨 구름 전달 시험이다(Docs/Design/Renderer 44.5a절 VC1): 장면 단일 값으로 보내고(km 그대로,
// 지면 albedo sRGB → 선형), 값이 바뀌면 다시(거부되면 다음 packet에 다시), 가장 최근 구름을 쓰며
// 숨기거나 빼면 앞 구름으로, 모두 없으면 끈다. 머티리얼을 바꾸면 새 것이 올라올 때까지 앞 구름을
// 그대로 그린다(개정 922).
namespace rocks::test {

namespace render_scene_volumetric_cloud_tests_file {

using namespace rocks::test::render_scene_test_support;

bool NearCloud(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

constexpr AssetId ThirdCloudAsset{Guid{0x52534c4600000000ull, 10}};

// 구름 머티리얼을 바꾸는 시험의 장면이다. 셋 다 아직 올라오지 않은 머티리얼로 시작한다.
struct CloudSwapRig {
    bool Begin() noexcept {
        for (const AssetId asset :
             {LightFunctionAsset, BrokenLightFunctionAsset, ThirdCloudAsset}) {
            rig.resources.Ensure(asset);
        }

        return rig.Begin();
    }

    bool SetMaterial(ObjectHandle cloud, AssetId asset, float layerHeight) noexcept {
        return IsTrue(rig.world->With<VolumetricCloudComponent>(
            cloud, [this, asset, layerHeight](VolumetricCloudComponent& value) noexcept {
                SoftObjectRef<Object> material(rig.allocator);
                return (asset.IsNull() || material.TryAssign(asset, {}).IsOk()) &&
                       value.SetMaterial(material).IsOk() &&
                       value.SetLayerHeight(layerHeight).IsOk();
            }));
    }

    void SetState(AssetId asset, MaterialRenderState state) noexcept {
        rig.resources.Ensure(asset).state = state;
    }

    // 한 프레임을 만들고 받아들인다. 변경은 이 프레임의 것이다.
    bool Step(bool accepted = true) noexcept {
        if (!rig.Frame(frame)) {
            return false;
        }

        const render::SceneChangeList& changes = frame.packets[0].changes;
        changed = changes.volumetricCloudChanged;
        if (changed) {
            cloud = changes.volumetricCloud;
        }

        pendingLoads = changes.pendingLoads;
        rig.connection->Commit(accepted);
        return true;
    }

    // 놓은 머티리얼은 렌더러 제거를 실은 packet의 마커 뒤에 풀린다.
    bool Drain() noexcept {
        return Step() && rig.Settle() && Step() && rig.Settle() && Step();
    }

    int32 Users(AssetId asset) noexcept {
        const FakeResources::Entry& entry = rig.resources.Ensure(asset);
        return entry.users + entry.unmeasuredUsers;
    }

    SceneRig rig;
    RenderSceneFrame frame;
    bool changed = false;
    // 마지막으로 보낸 구름이다. 보내지 않은 프레임에서는 그대로다.
    render::RenderVolumetricCloudDesc cloud;
    uint32 pendingLoads = 0;
};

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

// 새 머티리얼이 올라오는 동안 아무것도 보내지 않아 앞 구름이 남고, 올라오면 층의 값과 함께 바뀐다.
// 앞 머티리얼은 새 값이 받아들여진 뒤에 놓는다.
TEST(WorldIntegration_RenderSceneCloudMaterialSwapKeepsPrevious) {
    CloudSwapRig scene;
    REQUIRE(scene.Begin());
    const ObjectHandle cloud = scene.rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!cloud.IsNull());

    // 앞 머티리얼이 없으면 머티리얼 없이 먼저 보낸다.
    REQUIRE(scene.SetMaterial(cloud, LightFunctionAsset, 2.0f) && scene.Step());
    CHECK(scene.changed && scene.cloud.present && scene.cloud.material.IsNull());
    CHECK(scene.pendingLoads == 1);
    scene.SetState(LightFunctionAsset, MaterialRenderState::Ready);
    REQUIRE(scene.Step());
    REQUIRE(scene.changed && !scene.cloud.material.IsNull());
    const render::RenderMaterialId first = scene.cloud.material;
    CHECK(scene.pendingLoads == 0);

    // 바꾼 머티리얼이 올라오는 중이다. 앞 것을 놓지 않는다.
    REQUIRE(scene.SetMaterial(cloud, ThirdCloudAsset, 5.0f));
    for (int32 frame = 0; frame < 3; ++frame) {
        REQUIRE(scene.Step());
        CHECK(!scene.changed && scene.pendingLoads == 1);
    }

    REQUIRE(scene.Drain());
    CHECK(scene.Users(LightFunctionAsset) > 0 &&
          scene.rig.resources.Find(LightFunctionAsset)->releases == 0);

    // 올라왔다. 거부된 packet은 다시 보내고, 그때까지 앞 것을 쥔다.
    scene.SetState(ThirdCloudAsset, MaterialRenderState::Ready);
    REQUIRE(scene.Step(false));
    CHECK(scene.changed && scene.cloud.layerHeightKm == 5.0f);
    CHECK(scene.Users(LightFunctionAsset) > 0);
    REQUIRE(scene.Step());
    REQUIRE(scene.changed && !scene.cloud.material.IsNull());
    CHECK(!(scene.cloud.material == first) && scene.cloud.layerHeightKm == 5.0f);
    CHECK(scene.pendingLoads == 0);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(LightFunctionAsset) == 0 && scene.Users(ThirdCloudAsset) > 0);

    REQUIRE(scene.rig.world->DestroyComponent(cloud));
    REQUIRE(scene.Drain());
    CHECK(scene.Users(ThirdCloudAsset) == 0);
}

// 올라오는 중에 또 바꾸거나 되돌리거나 비운다. 기다리던 머티리얼은 모두 놓는다.
TEST(WorldIntegration_RenderSceneCloudMaterialSwapChangesMind) {
    CloudSwapRig scene;
    REQUIRE(scene.Begin());
    const ObjectHandle cloud = scene.rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!cloud.IsNull());
    scene.SetState(LightFunctionAsset, MaterialRenderState::Ready);
    REQUIRE(scene.SetMaterial(cloud, LightFunctionAsset, 2.0f) && scene.Step() && scene.Step());
    REQUIRE(!scene.cloud.material.IsNull());
    const render::RenderMaterialId first = scene.cloud.material;

    // A에서 B로 바꾸다가 C로 바꾼다. B는 한 번도 보내지 않는다.
    REQUIRE(scene.SetMaterial(cloud, BrokenLightFunctionAsset, 3.0f) && scene.Step());
    CHECK(!scene.changed);
    REQUIRE(scene.SetMaterial(cloud, ThirdCloudAsset, 4.0f) && scene.Step());
    CHECK(!scene.changed && scene.pendingLoads == 1);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(BrokenLightFunctionAsset) == 0 && scene.Users(LightFunctionAsset) > 0);

    // A로 되돌리면 기다리지 않고 바뀐 값을 보낸다.
    REQUIRE(scene.SetMaterial(cloud, LightFunctionAsset, 6.0f) && scene.Step());
    REQUIRE(scene.changed);
    CHECK(scene.cloud.material == first && scene.cloud.layerHeightKm == 6.0f);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(ThirdCloudAsset) == 0 && scene.Users(LightFunctionAsset) > 0);

    // 기다리는 중에 비우면 바로 머티리얼 없이 보낸다.
    REQUIRE(scene.SetMaterial(cloud, ThirdCloudAsset, 6.0f) && scene.Step());
    CHECK(!scene.changed);
    REQUIRE(scene.SetMaterial(cloud, AssetId{}, 6.0f) && scene.Step());
    CHECK(scene.changed && scene.cloud.present && scene.cloud.material.IsNull());
    CHECK(scene.pendingLoads == 0);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(ThirdCloudAsset) == 0 && scene.Users(LightFunctionAsset) == 0);
}

// 새 머티리얼이 실패하면 Warning 뒤 머티리얼 없이 보내고 앞 것을 놓는다.
TEST(WorldIntegration_RenderSceneCloudMaterialSwapFails) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    CloudSwapRig scene;
    REQUIRE(scene.Begin());
    const ObjectHandle cloud = scene.rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!cloud.IsNull());
    scene.SetState(LightFunctionAsset, MaterialRenderState::Ready);
    REQUIRE(scene.SetMaterial(cloud, LightFunctionAsset, 2.0f) && scene.Step() && scene.Step());
    REQUIRE(!scene.cloud.material.IsNull());

    REQUIRE(scene.SetMaterial(cloud, BrokenLightFunctionAsset, 3.0f) && scene.Step());
    CHECK(!scene.changed);
    scene.SetState(BrokenLightFunctionAsset, MaterialRenderState::Failed);
    REQUIRE(scene.Step());
    (void)logs.Pump();
    CHECK(scene.changed && scene.cloud.present && scene.cloud.material.IsNull());
    CHECK(scene.cloud.layerHeightKm == 3.0f && scene.pendingLoads == 0);
    CHECK(warnings.count == 1);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(LightFunctionAsset) == 0);
    REQUIRE(scene.rig.world->DestroyComponent(cloud));
    REQUIRE(scene.Drain());
    CHECK(scene.Users(BrokenLightFunctionAsset) == 0);
}

// 더 최근 구름의 머티리얼이 올라오는 동안 앞 구름이 남는다. 그 앞 구름이 장면에서 빠지면 렌더러가
// 놓인 머티리얼을 쥐지 않게 바로 머티리얼 없이 보낸다.
TEST(WorldIntegration_RenderSceneCloudMaterialOwnerRemoved) {
    CloudSwapRig scene;
    REQUIRE(scene.Begin());
    const ObjectHandle older = scene.rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!older.IsNull());
    scene.SetState(LightFunctionAsset, MaterialRenderState::Ready);
    REQUIRE(scene.SetMaterial(older, LightFunctionAsset, 2.0f) && scene.Step() && scene.Step());
    REQUIRE(!scene.cloud.material.IsNull());

    const ObjectHandle newer = scene.rig.AddLight<VolumetricCloudComponent>();
    REQUIRE(!newer.IsNull());
    REQUIRE(scene.SetMaterial(newer, ThirdCloudAsset, 7.0f) && scene.Step());
    CHECK(!scene.changed && scene.pendingLoads == 1);

    REQUIRE(scene.rig.world->DestroyComponent(older) && scene.Step());
    CHECK(scene.changed && scene.cloud.present && scene.cloud.material.IsNull());
    CHECK(scene.cloud.layerHeightKm == 7.0f && scene.pendingLoads == 1);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(LightFunctionAsset) == 0);

    // 기다리는 구름까지 빠지면 구름을 끄고 기다리던 머티리얼도 놓는다.
    REQUIRE(scene.rig.world->DestroyComponent(newer) && scene.Step());
    CHECK(scene.changed && !scene.cloud.present && scene.pendingLoads == 0);
    REQUIRE(scene.Drain());
    CHECK(scene.Users(ThirdCloudAsset) == 0);
}

} // namespace rocks::test
