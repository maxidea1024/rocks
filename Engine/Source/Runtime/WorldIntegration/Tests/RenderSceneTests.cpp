#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/DirectionalLightComponent.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <World/Environment/BoxReflectionCaptureComponent.generated.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Environment/PlaneReflectionCaptureComponent.generated.h>
#include <World/Environment/PlaneReflectionCaptureComponent.h>
#include <World/Environment/ReflectionCaptureComponent.generated.h>
#include <World/Environment/ReflectionSourceType.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.generated.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Environment/ReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.generated.h>
#include <World/Environment/SphereReflectionCapture.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/HeightFogComponent.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Environment/SkyAtmosphereComponent.h>
#include <World/Environment/SkyAtmosphereSettings.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/Lights/SpotLightComponent.generated.h>
#include <World/Lights/SpotLightComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 렌더 장면 송신 시험이다(Docs/Design/Renderer 23.7절 RS0b4b, 24.3절 RS1b): 실제 월드·정적
// 메시·광원 컴포넌트와 가짜 렌더 자원, Inline 렌더 lane(표지)으로 연결 규칙을 본다.
using namespace rocks;

namespace render_scene_tests_file {

using namespace rocks::test::render_scene_test_support;

// 머티리얼이 준비되기 전에는 인스턴스를 넣지 않고(기본 머티리얼은 첫 packet), 준비되면
// 메시·머티리얼 추가와 인스턴스 추가가 한 packet에 실린다. 한 프레임 여러 이동은 변환 항목 하나이고
// 다시 만들지 않는다. 받아들여지지 않은 packet의 변경은 다음 packet에 다시 실린다. 컴포넌트를
// 지우면 인스턴스· 메시·머티리얼 제거가 실리고, 자원은 lane 표지가 도달한 뒤에 놓인다.
TEST(WorldIntegration_RenderSceneSendsWhenReadyAndRetiresAfterMarker) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& first = frame.packets[0].changes;
    CHECK(first.adds.IsEmpty());
    CHECK(!first.engineDefaultMaterial.IsNull());
    REQUIRE(first.materialAdds.Size() == 1);
    CHECK(first.materialAdds[0].id == first.engineDefaultMaterial);
    // 메시는 준비돼 있어 첫 packet에 추가된다(인스턴스는 머티리얼을 기다린다).
    REQUIRE(first.meshAdds.Size() == 1);
    const render::RenderMeshId meshId = first.meshAdds[0].id;
    // 기다리는 인스턴스 수를 렌더러에 알린다(30.3절 RS7b4 — 반사 capture 미루기).
    CHECK(first.pendingLoads == 1);
    rig.connection->Commit(true);
    CHECK(rig.scene->PendingPrimitives() == 1 && rig.scene->LivePrimitives() == 0);

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& second = frame.packets[0].changes;
    CHECK(second.engineDefaultMaterial.IsNull() && second.pendingLoads == 0);
    REQUIRE(second.adds.Size() == 1 && second.meshAdds.IsEmpty() &&
            second.materialAdds.Size() == 1);
    CHECK(second.adds[0].desc.mesh == meshId);
    REQUIRE(second.adds[0].desc.sectionMaterials.Size() == 1);
    CHECK(second.adds[0].desc.sectionMaterials[0] == second.materialAdds[0].id);
    const render::RenderInstanceId instance = second.adds[0].id;
    rig.connection->Commit(true);
    CHECK(rig.scene->LivePrimitives() == 1);

    // 한 프레임 두 번 이동 → 변환 하나(마지막 위치), 다시 만들기 없음(추가 없음).
    const auto move = [&](double x) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [x](StaticMeshComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
            }));
    };
    REQUIRE(move(10.0));
    REQUIRE(move(20.0));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& moved = frame.packets[0].changes;
    CHECK(moved.adds.IsEmpty() && moved.removes.IsEmpty());
    REQUIRE(moved.transforms.Size() == 1);
    CHECK(moved.transforms[0].id == instance);
    CHECK(moved.transforms[0].localToWorld.GetTranslation().x == 20.0);
    CHECK(!moved.transforms[0].teleport);
    // 받아들여지지 않으면 다음 packet에 다시 실린다.
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.transforms.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.transforms.IsEmpty());
    rig.connection->Commit(true);

    // 텔레포트(Renderer 53.4절 FU4): velocity 지우기는 변환 항목에 실리고, 거부되면 다시,
    // 받아들여지면 한 번뿐이다. 이동만으로는 서지 않는다.
    REQUIRE(move(5000.0));
    REQUIRE(rig.world->With<StaticMeshComponent>(
        component, [](StaticMeshComponent& value) noexcept { value.ResetSceneVelocity(); }));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
        CHECK(frame.packets[0].changes.transforms[0].teleport);
        rig.connection->Commit(accepted);
    }

    REQUIRE(move(5010.0));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
    CHECK(!frame.packets[0].changes.transforms[0].teleport);
    rig.connection->Commit(true);

    // 지우면 인스턴스·메시·머티리얼 제거가 한 packet에 실리고 자원은 표지 뒤에 놓인다.
    REQUIRE(rig.world->DestroyComponent(component));
    // 거부된 프레임의 제거는 다음 packet에 다시 실린다(slot은 받아들여진 뒤에만 다시 쓴다).
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.meshRemoves.Size() == 1);
    rig.connection->Commit(false);
    CHECK(rig.connection->PendingReleases() == 2);
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& removed = frame.packets[0].changes;
    REQUIRE(removed.removes.Size() == 1);
    CHECK(removed.removes[0] == instance);
    CHECK(removed.meshRemoves.Size() == 1 && removed.materialRemoves.Size() == 1);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 2);
    CHECK(rig.resources.Find(MeshAsset)->releases == 0);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(MeshAsset)->releases == 1);
    CHECK(rig.resources.Find(MaterialAsset)->releases == 1);
}

// LOD 없는 빈 메시(MeshAnimationAssets 5.5.2절 5)는 그릴 것이 없을 뿐 기다리는 것이 아니다: 적재 중
// 수에 들지 않아 반사 capture를 막지 않고, 메시가 채워지면 그린다.
TEST(WorldIntegration_RenderSceneEmptyMeshIsNotPending) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.meshEmpty = true;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    RenderSceneFrame frame;
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(rig.Frame(frame));
        CHECK(frame.packets[0].changes.adds.IsEmpty() &&
              frame.packets[0].changes.pendingLoads == 0);
        rig.connection->Commit(true);
        CHECK(rig.scene->PendingPrimitives() == 0 && rig.scene->LivePrimitives() == 0);
    }

    rig.resources.meshEmpty = false;
    uint32 added = 0;
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(rig.Frame(frame));
        added += static_cast<uint32>(frame.packets[0].changes.adds.Size());
        rig.connection->Commit(true);
    }

    CHECK(added == 1 && rig.scene->LivePrimitives() == 1);
}

// 그리던 메시의 다음 LOD가 빈 메시면 앞 LOD를 붙들고 기다리지 않는다(옛 인스턴스를 뺀다). 채워지면
// 새 LOD로 그린다.
TEST(WorldIntegration_RenderSceneNextLodEmpty) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId first = frame.packets[0].changes.adds[0].id;
    rig.connection->Commit(true);

    rig.resources.meshEmpty = true;
    REQUIRE(IsTrue(
        rig.world->With<StaticMeshComponent>(component, [](StaticMeshComponent& value) noexcept {
            return value.SetForcedLodModel(2).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.removes.Size() == 1);
    CHECK(frame.packets[0].changes.removes[0] == first && frame.packets[0].changes.adds.IsEmpty());
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);

    rig.resources.meshEmpty = false;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.Size() == 1 && rig.scene->LivePrimitives() == 1);
    CHECK(rig.resources.lastMeshKey == (RenderMeshKey{MeshAsset, 1, RenderMeshKind::Static}));
    rig.connection->Commit(true);
}

// 오래 기다린다는 기록은 준비되지 않은 메시만 한 번 남긴다(빈 메시는 기다리는 것이 아니다).
TEST(WorldIntegration_RenderSceneLongWaitSkipsEmptyMesh) {
    class WaitSink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            waits += StringView(event.message)
                             .Contains("The mesh primitive of component",
                                       StringComparison::CaseSensitive)
                         ? 1
                         : 0;
            return Result<void>::Success();
        }

        uint32 waits = 0;
    };

    for (const bool empty : {true, false}) {
        WaitSink sink;
        SystemAllocator allocator;
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        LogSystem logs(allocator, config);
        REQUIRE(logs.Start() && logs.AddSink(sink));
        LogInstallScope installed(logs);
        SceneRig rig;
        REQUIRE(rig.Begin());
        rig.resources.meshEmpty = empty;
        rig.resources.meshReady = empty;
        ObjectHandle actor;
        REQUIRE(!rig.AddMesh(actor).IsNull());
        RenderSceneFrame frame;
        for (uint32 index = 0; index < RenderSceneLongWaitFrames + 2; ++index) {
            REQUIRE(rig.Frame(frame));
            rig.connection->Commit(true);
        }

        (void)logs.Pump();
        CHECK(sink.waits == (empty ? 0u : 1u));
    }
}

// packet을 만든 뒤 받아들여지기 전에 옮긴 것은 그 packet이 추가를 실었든 이동을 실었든 다음
// packet에 실린다(미리보기 바닥처럼 view를 채우면서 옮기는 경우).
TEST(WorldIntegration_RenderSceneKeepsMovesMadeBeforeCommit) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const auto move = [&](double x) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [x](StaticMeshComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
            }));
    };

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    REQUIRE(move(10.0));
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
    CHECK(frame.packets[0].changes.transforms[0].localToWorld.GetTranslation().x == 10.0);
    REQUIRE(move(20.0));
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
    CHECK(frame.packets[0].changes.transforms[0].localToWorld.GetTranslation().x == 20.0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.transforms.IsEmpty());
    rig.connection->Commit(true);
}

// 정적 메시의 고정 LOD다(MeshEditor 13.3절 MXR17): 메시를 기다리는 동안 바꿔도, 그린 뒤 바꿔도 그
// 번호의 메시를 요청하고, 그린 뒤에는 인스턴스를 둔 채 메시만 바꾼다. LOD 수보다 큰 번호는 마지막
// LOD다.
TEST(WorldIntegration_RenderSceneStaticForcedLod) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    const auto force = [&](int32 model) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [model](StaticMeshComponent& value) noexcept {
                return value.SetForcedLodModel(model).IsOk();
            }));
    };

    // 머티리얼을 기다리는 동안 LOD 0 → LOD 1.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.resources.lastMeshKey == (RenderMeshKey{MeshAsset, 0, RenderMeshKind::Static}));
    CHECK(rig.scene->PendingPrimitives() == 1);
    REQUIRE(force(2));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.resources.lastMeshKey == (RenderMeshKey{MeshAsset, 1, RenderMeshKind::Static}));

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId first = frame.packets[0].changes.adds[0].id;
    const render::RenderMeshId firstMesh = frame.packets[0].changes.adds[0].desc.mesh;
    rig.connection->Commit(true);

    // 그린 뒤 마지막 LOD로(범위를 넘는 번호는 자른다).
    constexpr int32 BeyondLastLod = 9;
    REQUIRE(force(BeyondLastLod));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastMeshKey ==
          (RenderMeshKey{MeshAsset, MeshLodCount - 1, RenderMeshKind::Static}));
    const render::SceneChangeList& changed = frame.packets[0].changes;
    REQUIRE(changed.meshUpdates.Size() == 1);
    CHECK(changed.removes.IsEmpty() && changed.adds.IsEmpty());
    CHECK(changed.meshUpdates[0].id == first && changed.meshUpdates[0].mesh != firstMesh);
    rig.connection->Commit(true);

    // 자동은 LOD 0이다.
    REQUIRE(force(0));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.lastMeshKey == (RenderMeshKey{MeshAsset, 0, RenderMeshKind::Static}));
    CHECK(rig.scene->LivePrimitives() == 1);
    rig.connection->Commit(true);
}

// 새 LOD의 메시와 머티리얼이 모두 준비될 때까지 앞 LOD를 그대로 그린다. section 수가 다른 LOD로
// 바꾸면 머티리얼도 그 LOD의 section 순서다. 기다리다 되돌리면 아무것도 바뀌지 않고, 새 LOD가
// 실패하면 앞 LOD로 가리지 않는다.
TEST(WorldIntegration_RenderSceneKeepsLodUntilNextIsReady) {
    constexpr AssetId SecondMaterial{Guid{0x52534d4154000000ull, 12}};
    SceneRig rig;
    REQUIRE(rig.Begin());
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    REQUIRE(IsTrue(
        rig.world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
            StaticMeshLoadInfo info(rig.allocator);
            info.materialSlotCount = 2;
            info.renderLodCount = MeshLodCount;
            return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                   info.renderSlotMaterials.TryPushBack(SecondMaterial).IsOk() &&
                   value.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        })));
    const auto force = [&](int32 model) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [model](StaticMeshComponent& value) noexcept {
                return value.SetForcedLodModel(model).IsOk();
            }));
    };
    // 한 프레임을 돌리고 인스턴스가 그대로인지 본다(새 LOD를 기다리는 동안은 대기로 센다).
    RenderSceneFrame frame;
    const auto unchanged = [&]() noexcept {
        const bool same = rig.Frame(frame) && frame.packets[0].changes.adds.IsEmpty() &&
                          frame.packets[0].changes.removes.IsEmpty() &&
                          frame.packets[0].changes.meshUpdates.IsEmpty() &&
                          rig.scene->LivePrimitives() + rig.scene->PendingPrimitives() == 1;
        rig.connection->Commit(true);
        return same;
    };

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(frame.packets[0].changes.adds[0].desc.sectionMaterials.Size() == 1);
    const render::RenderInstanceId first = frame.packets[0].changes.adds[0].id;
    rig.connection->Commit(true);

    // 메시를 기다린다 → 머티리얼을 기다린다 → 한 packet에서 바꾼다.
    rig.resources.waitingLod = 1;
    rig.resources.twoSectionLod = 1;
    REQUIRE(force(2));
    CHECK(unchanged());
    // 컴포넌트가 고른 LOD가 아니라 그리는 LOD를 답한다.
    CHECK(rig.scene->FindInstanceLod(first) == 0u);
    CHECK(rig.resources.lastMeshKey == (RenderMeshKey{MeshAsset, 1, RenderMeshKind::Static}));
    CHECK(unchanged());
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(unchanged());
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.meshUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.removes.IsEmpty() && frame.packets[0].changes.adds.IsEmpty());
    CHECK(frame.packets[0].changes.meshUpdates[0].id == first);
    const Span<const render::RenderMaterialId> materials =
        frame.packets[0].changes.meshUpdates[0].sectionMaterials;
    REQUIRE(materials.Size() == 2);
    CHECK(!materials[0].IsNull() && !materials[1].IsNull() && materials[0] != materials[1]);
    // 받아들여지기 전에는 앞 LOD를 그린다.
    CHECK(rig.scene->FindInstanceLod(first) == 0u);
    rig.connection->Commit(true);
    CHECK(rig.scene->FindInstanceLod(first) == 1u);

    // 준비되지 않은 LOD로 갔다가 되돌린다.
    rig.resources.waitingLod = 2;
    REQUIRE(force(3));
    CHECK(unchanged());
    // 앞 LOD를 그리며 기다리는 것도 준비 중이다(반사 capture가 이 수를 본다).
    CHECK(rig.scene->PendingPrimitives() == 1);
    REQUIRE(force(2));
    CHECK(unchanged());
    CHECK(rig.scene->PendingPrimitives() == 0);

    // section 하나인 LOD로 돌아가면 머티리얼도 하나다.
    REQUIRE(force(1));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.meshUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.meshUpdates[0].id == first);
    CHECK(frame.packets[0].changes.meshUpdates[0].sectionMaterials.Size() == 1);
    rig.connection->Commit(true);

    // 실패한 LOD다.
    rig.resources.waitingLodFailed = true;
    REQUIRE(force(3));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.removes.Size() == 1 && frame.packets[0].changes.adds.IsEmpty());
    // 더 올 것이 없으므로 적재 중으로 세지 않는다.
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);

    // 기다리는 LOD를 쥔 채 컴포넌트를 지워도 잡은 자원을 모두 놓는다.
    REQUIRE(force(1));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.scene->LivePrimitives() == 1);
    rig.resources.waitingLodFailed = false;
    REQUIRE(force(3));
    CHECK(unchanged());
    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(MeshAsset)->users == 0);
    CHECK(rig.resources.Find(MaterialAsset)->users == 0);
    CHECK(rig.resources.Find(SecondMaterial)->users == 0);
}

// 숨은 컴포넌트는 장면에 넣지 않는다(UE ShouldComponentAddToScene). 보이게 하면 Render 상태를 다시
// 만들어 들어간다.
TEST(WorldIntegration_RenderSceneSkipsHiddenComponents) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.world->With<StaticMeshComponent>(
        component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(false); }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty());
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<StaticMeshComponent>(
        component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    // 같은 프레임에 준비된 인스턴스의 메시·머티리얼 추가가 같은 packet에 함께 실린다(리뷰 — 전역
    // 추가는 모든 월드 Prepare 뒤에 정한다).
    const render::SceneChangeList& shown = frame.packets[0].changes;
    REQUIRE(shown.adds.Size() == 1);
    REQUIRE(shown.meshAdds.Size() == 1 && shown.materialAdds.Size() == 1);
    CHECK(shown.adds[0].desc.mesh == shown.meshAdds[0].id);
    CHECK(shown.adds[0].desc.sectionMaterials[0] == shown.materialAdds[0].id);
    rig.connection->Commit(true);
}

// 인스턴스 플래그는 추가 때 컴포넌트에서 채운다(Renderer 26.3절): 메시 컴포넌트 기본은 그림자
// caster(UE UMeshComponent CastShadow 참)이고 이동성 기본은 Movable(UE USceneComponent)이다.
// castShadow·castDynamicShadow·이동성을 바꾸면 Render 상태를 다시 만들어 새 플래그로 다시 추가된다.
// 숨은 컴포넌트는 castHiddenShadow면 Visible 없이 caster로만 들어간다(UE
// ShouldComponentAddToScene).
TEST(WorldIntegration_RenderSceneFillsInstanceFlags) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const auto addedFlags = [&](uint32& flags) noexcept {
        RenderSceneFrame frame;
        if (!rig.Frame(frame) || frame.packets.Size() != 1 ||
            frame.packets[0].changes.adds.Size() != 1) {
            return false;
        }

        flags = frame.packets[0].changes.adds[0].desc.flags;
        rig.connection->Commit(true);
        return true;
    };
    const auto edit = [&](auto&& function) noexcept {
        return rig.world->With<StaticMeshComponent>(component, function).IsOk();
    };

    uint32 flags = 0;
    constexpr uint32 MovableVisible = render::RenderInstanceVisible | render::RenderInstanceMovable;
    REQUIRE(addedFlags(flags));
    CHECK(flags == (MovableVisible | render::RenderInstanceCastShadow));

    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetCastDynamicShadow(false); }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == MovableVisible);

    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetCastDynamicShadow(true);
        value.SetCastShadow(false);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == MovableVisible);

    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetCastShadow(true);
        value.SetMobility(ComponentMobility::Static);
    }));
    REQUIRE(addedFlags(flags));
    constexpr uint32 StaticCaster = render::RenderInstanceVisible |
                                    render::RenderInstanceCastShadow |
                                    render::RenderInstanceCastsStaticShadow |
                                    render::RenderInstanceSingleSampleStationaryShadow;
    CHECK(flags == StaticCaster);

    // 정적 그림자(Renderer 30.6.6절 RS7e2c — castShadow ∧ castStaticShadow)를 끈다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetCastStaticShadow(false); }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (StaticCaster & ~render::RenderInstanceCastsStaticShadow));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetCastStaticShadow(true); }));
    REQUIRE(addedFlags(flags));

    // 주 pass·capture 표시 셋(Renderer 53.2절 FU2)과 광선 추적(RayScene 4.11절)은 끌 때만 플래그가
    // 켜진다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetRenderInMainPass(false);
        value.SetVisibleInReflectionCaptures(false);
        value.SetVisibleInRealTimeSkyCaptures(false);
        value.SetVisibleInRayTracing(false);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags ==
          (StaticCaster | render::RenderInstanceNoMainPass |
           render::RenderInstanceNoReflectionCapture | render::RenderInstanceNoRealTimeSkyCapture |
           render::RenderInstanceNoRayTracing));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetRenderInMainPass(true);
        value.SetVisibleInReflectionCaptures(true);
        value.SetVisibleInRealTimeSkyCaptures(true);
        value.SetVisibleInRayTracing(true);
    }));
    REQUIRE(addedFlags(flags));

    // 그림자 시전 방식 셋(Renderer 53.3절 FU3)이다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetCastShadowAsTwoSided(true);
        value.SetCastInsetShadow(true);
        value.SetSelfShadowOnly(true);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (StaticCaster | render::RenderInstanceCastShadowTwoSided |
                    render::RenderInstanceCastInsetShadow | render::RenderInstanceSelfShadowOnly));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetCastShadowAsTwoSided(false);
        value.SetCastInsetShadow(false);
        value.SetSelfShadowOnly(false);
    }));
    REQUIRE(addedFlags(flags));

    // 거리장·간접 조명 기여 셋(Renderer 37.5b절 RD2a)과 발광 광원(37.5f절 RD3b)이다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetEmissiveLightSource(true);
        value.SetAffectDistanceFieldLighting(false);
        value.SetAffectDynamicIndirectLighting(false);
        value.SetAffectIndirectLightingWhileHidden(true);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags ==
          (StaticCaster | render::RenderInstanceNoDistanceField |
           render::RenderInstanceNoDynamicIndirect | render::RenderInstanceIndirectWhileHidden |
           render::RenderInstanceEmissiveLightSource));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetEmissiveLightSource(false);
        value.SetAffectDistanceFieldLighting(true);
        value.SetAffectIndirectLightingWhileHidden(false);
    }));
    REQUIRE(addedFlags(flags));
    REQUIRE(edit(
        [](StaticMeshComponent& value) noexcept { value.SetAffectDynamicIndirectLighting(true); }));
    REQUIRE(addedFlags(flags));

    // Polyte 플래그 둘(Docs/Design/Polyte 1.3절)이다. 끄는 두 설정은 같은 플래그다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetDisallowNanite(true);
        value.SetForceNaniteForMasked(true);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (StaticCaster | render::RenderInstanceNoPolyte |
                    render::RenderInstancePolyteForceMasked));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetDisallowNanite(false);
        value.SetForceNaniteForMasked(false);
        value.SetForceDisableNanite(true);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (StaticCaster | render::RenderInstanceNoPolyte));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetForceDisableNanite(false); }));
    REQUIRE(addedFlags(flags));

    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetVisibility(false); }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty() && frame.packets[0].changes.removes.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetCastHiddenShadow(true); }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (StaticCaster & ~render::RenderInstanceVisible));
    // 숨은 caster도 그림자를 끄면 장면에서 빠진다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty() && frame.packets[0].changes.removes.Size() == 1);
    rig.connection->Commit(true);
    // 숨어도 간접 조명에 기여하면 그리지 않고 장면에만 남고, 동적 간접 조명을 끄면 빠진다.
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetAffectIndirectLightingWhileHidden(true);
    }));
    REQUIRE(addedFlags(flags));
    CHECK(flags == (render::RenderInstanceIndirectWhileHidden |
                    render::RenderInstanceSingleSampleStationaryShadow));
    REQUIRE(edit([](StaticMeshComponent& value) noexcept {
        value.SetAffectDynamicIndirectLighting(false);
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.adds.IsEmpty() && frame.packets[0].changes.removes.Size() == 1);
    rig.connection->Commit(true);
}

// 메시 추가를 실은 packet마다 캐시에 알리고, 거부되면 되돌린다(Renderer 37.5b절 — 거리장 소스의
// 참조). 받아들여진 뒤에는 다시 알리지 않는다.
TEST(WorldIntegration_RenderSceneCountsMeshAdds) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    REQUIRE(!rig.AddMesh(actor).IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.meshAdds.Size() == 1);
    CHECK(rig.resources.Find(MeshAsset)->meshAddsSent == 1 &&
          rig.resources.Find(MeshAsset)->meshAddsUnsent == 0);
    rig.connection->Commit(false);
    CHECK(rig.resources.Find(MeshAsset)->meshAddsUnsent == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.meshAdds.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.meshAdds.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(MeshAsset)->meshAddsSent == 2 &&
          rig.resources.Find(MeshAsset)->meshAddsUnsent == 1);
}

// 그리기 거리와 WPO 값(Renderer 53.5절 FU5)이 추가에 실리고, 바꾸면 인스턴스를 다시 추가한다.
TEST(WorldIntegration_RenderSceneSendsDrawDistanceAndWorldOffset) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    render::RenderInstanceDesc desc;
    const auto added = [&]() noexcept {
        RenderSceneFrame frame;
        if (!rig.Frame(frame) || frame.packets.Size() != 1 ||
            frame.packets[0].changes.adds.Size() != 1) {
            return false;
        }

        desc = frame.packets[0].changes.adds[0].desc;
        rig.connection->Commit(true);
        return true;
    };
    REQUIRE(added());
    CHECK(desc.minDrawDistance == 0.0 && desc.maxDrawDistance == 0.0);
    CHECK(desc.evaluateWorldPositionOffset && desc.worldPositionOffsetWritesVelocity &&
          desc.worldPositionOffsetDisableDistance == 0.0);
    CHECK(desc.distanceFieldSelfShadowBias == 0.0f);
    CHECK(desc.shadowCacheBehavior == render::RenderShadowCacheBehavior::Auto);

    REQUIRE(
        rig.world->With<StaticMeshComponent>(component, [](StaticMeshComponent& value) noexcept {
            CHECK(value.SetMinDrawDistance(50.0f) && value.SetDesiredMaxDrawDistance(4000.0f) &&
                  value.SetWorldPositionOffsetDisableDistance(2500));
            value.SetEvaluateWorldPositionOffset(false);
            value.SetWorldPositionOffsetWritesVelocity(false);
            value.SetOverrideDistanceFieldSelfShadowBias(true);
            CHECK(value.SetDistanceFieldSelfShadowBias(15.0f));
        }));
    REQUIRE(added());
    CHECK(desc.minDrawDistance == 50.0 && desc.maxDrawDistance == 4000.0);
    CHECK(!desc.evaluateWorldPositionOffset && !desc.worldPositionOffsetWritesVelocity &&
          desc.worldPositionOffsetDisableDistance == 2500.0);
    CHECK(desc.distanceFieldSelfShadowBias == 15.0f);

    // 가상 그림자의 캐시 방식(VirtualShadows 13.3절)은 바꿀 때마다 인스턴스를 다시 추가한다.
    constexpr ShadowCacheBehavior Behaviors[] = {
        ShadowCacheBehavior::Always, ShadowCacheBehavior::Rigid, ShadowCacheBehavior::Static};
    constexpr render::RenderShadowCacheBehavior Sent[] = {
        render::RenderShadowCacheBehavior::Always, render::RenderShadowCacheBehavior::Rigid,
        render::RenderShadowCacheBehavior::Static};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(rig.world->With<StaticMeshComponent>(
            component, [behavior = Behaviors[index]](StaticMeshComponent& value) noexcept {
                value.SetShadowCacheBehavior(behavior);
            }));
        REQUIRE(added());
        CHECK(desc.shadowCacheBehavior == Sent[index]);
    }
}

// custom depth 값(Renderer 51.9.5절 PP6b)이 추가에 실리고, 바꾸면 인스턴스를 다시 추가한다.
TEST(WorldIntegration_RenderSceneSendsCustomDepth) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    CHECK(frame.packets[0].changes.adds[0].desc.customDepth == render::RenderCustomDepthDesc{});
    rig.connection->Commit(true);

    REQUIRE(
        rig.world->With<StaticMeshComponent>(component, [](StaticMeshComponent& value) noexcept {
            value.SetRenderCustomDepth(true);
            CHECK(value.SetCustomDepthStencilValue(200));
            CHECK(value.SetCustomDepthStencilWriteMask(RendererStencilMask::Mask8));
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    render::RenderCustomDepthDesc expected;
    expected.enabled = true;
    expected.stencilValue = 200;
    expected.stencilMask = render::RenderStencilMask::Mask8;
    CHECK(frame.packets[0].changes.adds[0].desc.customDepth == expected);
    rig.connection->Commit(true);
}

// 가상 텍스처 필드(Docs/Design/VirtualTexture 8.1절)가 추가에 실린다. 빈 참조, 에셋 안의 객체,
// 되풀이된 참조는 빠지고, 바꾸면 인스턴스를 다시 추가한다.
TEST(WorldIntegration_RenderSceneSendsVirtualTextures) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    CHECK(frame.packets[0].changes.adds[0].desc.virtualTexture.textures.IsEmpty());
    rig.connection->Commit(true);

    const AssetId first{Guid{0x5654, 1}};
    const AssetId second{Guid{0x5654, 2}};
    SystemAllocator allocator;
    Array<SoftObjectRef<Object>> textures(allocator);
    const auto push = [&](AssetId asset, StringView path) noexcept {
        SoftObjectRef<Object> texture(allocator);
        return texture.TryAssign(asset, path) && textures.TryPushBack(Move(texture));
    };
    REQUIRE(push(first, StringView()) && push(AssetId{}, StringView()));
    REQUIRE(push(second, StringView("Inner")) && push(first, StringView()));
    REQUIRE(push(second, StringView()));
    REQUIRE(
        rig.world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
            CHECK(value.SetVirtualTextures(textures.View()));
            CHECK(value.SetVirtualTextureLodBias(-3) && value.SetVirtualTextureCullMips(2) &&
                  value.SetVirtualTextureMinCoverage(5));
            CHECK(value.SetVirtualTextureMainPass(VirtualTextureMainPass::Never));
            value.SetCastHiddenShadow(true);
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    const render::RenderPrimitiveVirtualTextureDesc& sent =
        frame.packets[0].changes.adds[0].desc.virtualTexture;
    REQUIRE(sent.textures.Size() == 2);
    CHECK(sent.textures[0].asset == first && sent.textures[1].asset == second);
    CHECK(sent.lodBias == -3 && sent.cullMips == 2 && sent.minCoverage == 5);
    CHECK(sent.mainPass == render::RenderVirtualTextureMainPass::Never);
    CHECK(sent.castHiddenShadow);
    rig.connection->Commit(true);
}

// 기본 머티리얼이 Ready 전에는 packet을 만들지 않는다(엔진 시작 gate 대용).
TEST(WorldIntegration_RenderSceneWaitsForEngineDefault) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).state = MaterialRenderState::Loading;
    CHECK(!rig.connection->IsReady());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets.IsEmpty());
    rig.connection->Commit(true);
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(!frame.packets[0].changes.engineDefaultMaterial.IsNull());
    rig.connection->Commit(true);
}

// Stop: 월드가 남으면 거부하고, 없으면 기본 머티리얼까지 관리용 packet으로 빼며 lane 표지 뒤에
// 자원을 놓는다(렌더러가 빌린 머티리얼 데이터를 연결보다 오래 쥐지 않는다 — RocksStrata 37.13절 5).
TEST(WorldIntegration_RenderSceneStopRemovesEngineDefault) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.Ensure(EngineDefaultSurfaceMaterialId).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::RenderMaterialId engineDefault = frame.packets[0].changes.engineDefaultMaterial;
    REQUIRE(!engineDefault.IsNull());
    rig.connection->Commit(true);

    rig.connection->Stop();
    CHECK(rig.connection->PendingReleases() == 0 && rig.connection->LiveMaterials() == 1);

    const render::RenderSceneId scene = rig.scene->SceneId();
    rig.world.Reset();
    rig.connection->Stop();
    CHECK(rig.connection->PendingReleases() == 1);
    CHECK(rig.connection->LiveMaterials() == 0);
    const auto build = [&]() noexcept {
        (void)rig.arena.Reset();
        rig.connection->Update();
        return rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame).IsOk();
    };
    // 거부된 packet의 제거는 다시 싣는다.
    REQUIRE(build());
    rig.connection->Commit(false);
    REQUIRE(build());
    REQUIRE(frame.removedScenes.Size() == 1);
    CHECK(frame.removedScenes[0] == scene);
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.releaseEngineDefaultMaterial);
    REQUIRE(frame.packets[0].changes.materialRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.materialRemoves[0] == engineDefault);
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(EngineDefaultSurfaceMaterialId)->releases == 0);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.connection->PendingReleases() == 0);
    CHECK(rig.resources.Find(EngineDefaultSurfaceMaterialId)->releases == 1);
    // 소멸이 다시 놓지 않는다.
    rig.connection.Reset();
    CHECK(rig.resources.Find(EngineDefaultSurfaceMaterialId)->releases == 1);
}

// 기본 머티리얼을 렌더러에 보낸 적이 없으면 Stop이 바로 놓는다(보낼 packet이 없다).
TEST(WorldIntegration_RenderSceneStopBeforeFirstFrame) {
    SceneRig rig;
    REQUIRE(rig.StartConnection());
    rig.connection->Stop();
    CHECK(rig.connection->PendingReleases() == 0 && rig.connection->LiveMaterials() == 0);
    CHECK(rig.resources.Find(EngineDefaultSurfaceMaterialId)->releases == 1);
    rig.connection->Update();
}

// 카메라 칸만 채우는 view 공급 함수다(시간은 연결이 월드 시계로 미리 채운다).
uint32 CameraOnlyView(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)user;
    (void)world;
    out[0].cameraLocation = Vec3d(0.0, 0.0, 100.0);
    return 1;
}

// 후처리 머티리얼을 건 view다. user는 값을 만들 배열(항목 둘, 값 셋)이고 돌아온 뒤 지워진다.
struct PostMaterialViewSource {
    render::ViewPostMaterial entries[2];
    Vec4d values[3];
};

uint32 PostMaterialView(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)world;
    auto& source = *static_cast<PostMaterialViewSource*>(user);
    source.values[0] = Vec4d::Splat(1.0);
    source.values[1] = Vec4d::Splat(2.0);
    source.values[2] = Vec4d::Splat(3.0);
    source.entries[0].material = render::RenderMaterialId{SlotHandle{4, 1}};
    source.entries[0].parameterValues = Span<const Vec4d>(source.values, 3);
    source.entries[1].material = render::RenderMaterialId{SlotHandle{5, 1}};
    out[0].postMaterials = source.entries;
    return 2;
}

// 목록과 값은 packet arena에 복사된다(Renderer 51.9.7절 PP6d).
TEST(WorldIntegration_RenderScenePostMaterialsCopied) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    PostMaterialViewSource source;
    RenderSceneFrame frame;
    (void)rig.arena.Reset();
    REQUIRE(rig.world->Tick(1.0 / 60.0));
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &PostMaterialView, &source, frame));
    source = PostMaterialViewSource{};
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].views.Size() == 2);
    const Span<const render::ViewPostMaterial> copied = frame.packets[0].views[0].postMaterials;
    REQUIRE(copied.Size() == 2);
    CHECK((copied[0].material == render::RenderMaterialId{SlotHandle{4, 1}}));
    REQUIRE(copied[0].parameterValues.Size() == 3);
    CHECK(copied[0].parameterValues[0] == Vec4d::Splat(1.0) &&
          copied[0].parameterValues[2] == Vec4d::Splat(3.0));
    CHECK((copied[1].material == render::RenderMaterialId{SlotHandle{5, 1}}));
    CHECK(copied[1].parameterValues.IsEmpty());
    CHECK(frame.packets[0].views[1].postMaterials.IsEmpty());
    rig.connection->Commit(true);
}

// view 둘(41.6b절 RS14b — 같은 World의 viewport 둘)이다.
uint32 TwoViews(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)user;
    (void)world;
    out[0].id = render::ViewId{SlotHandle{0, 1}};
    out[0].cameraLocation = Vec3d(0.0, 0.0, 100.0);
    out[1].id = render::ViewId{SlotHandle{1, 1}};
    out[1].cameraLocation = Vec3d(0.0, 0.0, 200.0);
    return 2;
}

uint32 NoViews(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)user;
    (void)world;
    (void)out;
    return 0;
}

// 칸 수를 넘겨 돌려주는 계약 위반 공급 함수다.
uint32 TooManyViews(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)user;
    (void)world;
    return static_cast<uint32>(out.Size()) + 1;
}

// 시간을 고정하는 view 공급 함수다(시험·캡처가 덮어쓰는 경우).
constexpr float PinnedViewTime = 42.0f;

uint32 PinnedTimeView(void* user, World& world, Span<render::ViewDesc> out) noexcept {
    (void)user;
    (void)world;
    out[0].time = PinnedViewTime;
    return 1;
}

constexpr double ViewTimeTolerance = 1e-5;

bool NearSeconds(double value, double expected) noexcept {
    return value >= expected - ViewTimeTolerance && value <= expected + ViewTimeTolerance;
}

// view 시간(23장 RS0b 송신, UE UWorld::GetTime()): time은 게임 시간(pause면 멈춤), realTime은
// unscaled 시간(pause에도 감), deltaTime은 시간 배율을 곱한 마지막 delta다(UE DeltaTimeSeconds —
// pause에도 감). 공급 함수가 바꾼 값이 이긴다.
TEST(WorldIntegration_RenderSceneFillsViewTimeFromWorldClock) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    constexpr double Step = 1.0 / 60.0;
    constexpr int32 RunningSteps = 3;
    for (int32 index = 0; index < RunningSteps; ++index) {
        REQUIRE(rig.world->Tick(Step));
    }

    RenderSceneFrame frame;
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &CameraOnlyView, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    REQUIRE(frame.packets[0].views.Size() == 1);
    const render::ViewDesc& running = frame.packets[0].views[0];
    CHECK(running.cameraLocation.z == 100.0);
    CHECK(running.time > 0.0f);
    CHECK(NearSeconds(running.time, rig.world->Clock().GameTimeSeconds()));
    CHECK(NearSeconds(running.time, RunningSteps * Step));
    CHECK(NearSeconds(running.realTime, rig.world->Clock().UnscaledTimeSeconds()));
    CHECK(NearSeconds(running.deltaTime, Step));
    CHECK(NearSeconds(running.realDeltaTime, Step) && !running.worldPaused);
    const float runningTime = running.time;
    const float runningRealTime = running.realTime;
    rig.connection->Commit(true);

    // pause: 게임 시간은 멈추고 real 시간과 delta는 간다(UE와 같음).
    rig.world->SetPaused(true);
    (void)rig.arena.Reset();
    REQUIRE(rig.world->Tick(Step));
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &CameraOnlyView, nullptr, frame));
    REQUIRE(frame.packets[0].views.Size() == 1);
    const render::ViewDesc& paused = frame.packets[0].views[0];
    CHECK(paused.time == runningTime);
    CHECK(NearSeconds(paused.deltaTime, Step));
    CHECK(NearSeconds(paused.realDeltaTime, Step) && paused.worldPaused);
    CHECK(NearSeconds(paused.realTime, runningRealTime + Step));
    rig.connection->Commit(true);

    // 시간 배율: time과 delta가 배율만큼 느리게 간다.
    constexpr double HalfScale = 0.5;
    rig.world->SetPaused(false);
    REQUIRE(rig.world->Clock().SetTimeScale(HalfScale));
    (void)rig.arena.Reset();
    REQUIRE(rig.world->Tick(Step));
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &CameraOnlyView, nullptr, frame));
    REQUIRE(frame.packets[0].views.Size() == 1);
    const render::ViewDesc& scaled = frame.packets[0].views[0];
    CHECK(NearSeconds(scaled.deltaTime, Step * HalfScale));
    CHECK(NearSeconds(scaled.realDeltaTime, Step) && !scaled.worldPaused);
    CHECK(NearSeconds(scaled.time, runningTime + Step * HalfScale));
    rig.connection->Commit(true);

    // 공급 함수가 시간을 덮어쓰면 그 값이다.
    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &PinnedTimeView, nullptr, frame));
    REQUIRE(frame.packets[0].views.Size() == 1);
    CHECK(frame.packets[0].views[0].time == PinnedViewTime);
    rig.connection->Commit(true);
}

// World당 view 목록(Docs/Design/Renderer 41.6b절 RS14b): view 둘은 순서대로 실리고 둘 다 월드
// 시간을 받는다. 0개면 view가 없다. 칸 수를 넘기면 BuildFrame이 InvalidArgument이고, 다음 프레임은
// 다시 만들어진다. 그린 view의 카메라 위치가 World에 남고(엔진 런타임 43.12절 ERD235), view가 없는
// 프레임은 마지막 값을 지우지 않는다.
TEST(WorldIntegration_RenderSceneViewListPerWorld) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    constexpr double Step = 1.0 / 60.0;
    REQUIRE(rig.world->Tick(Step));

    RenderSceneFrame frame;
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &TwoViews, nullptr, frame));
    REQUIRE(frame.packets.Size() == 1);
    REQUIRE(frame.packets[0].views.Size() == 2);
    CHECK((frame.packets[0].views[0].id == render::ViewId{SlotHandle{0, 1}}));
    CHECK((frame.packets[0].views[1].id == render::ViewId{SlotHandle{1, 1}}));
    CHECK(frame.packets[0].views[1].cameraLocation.z == 200.0);
    CHECK(NearSeconds(frame.packets[0].views[1].time, rig.world->Clock().GameTimeSeconds()));
    CHECK(NearSeconds(frame.packets[0].views[1].deltaTime, Step));
    REQUIRE(rig.world->ViewLocations().Size() == 2);
    CHECK(rig.world->ViewLocations()[0].z == 100.0 && rig.world->ViewLocations()[1].z == 200.0);
    rig.connection->Commit(true);

    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &NoViews, nullptr, frame));
    CHECK(frame.packets[0].views.IsEmpty());
    CHECK(rig.world->ViewLocations().Size() == 2);
    rig.connection->Commit(true);

    (void)rig.arena.Reset();
    rig.connection->Update();
    CHECK(rig.connection->BuildFrame(rig.arena, &TooManyViews, nullptr, frame).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!rig.connection->IsBuildOpen());

    (void)rig.arena.Reset();
    rig.connection->Update();
    REQUIRE(rig.connection->BuildFrame(rig.arena, &TwoViews, nullptr, frame));
    CHECK(frame.packets[0].views.Size() == 2);
    rig.connection->Commit(true);
}

constexpr double LightTolerance = 1e-3;

bool Near(double value, double expected, double tolerance = LightTolerance) noexcept {
    return value >= expected - tolerance && value <= expected + tolerance;
}

// point 광원(24.3절): 추가는 단위 변환한 셰이더 값(Unitless × 16, 역제곱이면 falloff 0, 원뿔 (−2,
// 1)) 이다. 세기만 바꾸면 id를 유지한 값 교체, 한 프레임 여러 이동은 변환 하나, 값과 이동이 같은
// 프레임이면 값 교체 하나(최종 위치)다. 받아들여지지 않으면 다시 실린다. 세기 0은 제거(다시
// 만들기), 다시 켜면 새 id 추가, 컴포넌트를 지우면 제거다.
TEST(WorldIntegration_RenderSceneSendsPointLight) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle light = rig.AddLight<PointLightComponent>();
    REQUIRE(!light.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.lightAdds.Size() == 1);
    const render::RenderLightDesc& desc = added.lightAdds[0].desc;
    const render::RenderLightId id = added.lightAdds[0].id;
    CHECK(desc.kind == render::RenderLightKind::Point);
    constexpr double LegacyUnitlessScale = 16.0;
    CHECK(Near(desc.color.x, LocalLightComponent::DefaultLocalIntensity * LegacyUnitlessScale));
    CHECK(desc.falloffExponent == 0.0f);
    CHECK(desc.cosOuterCone == render::RenderPointLightCosOuterCone);
    CHECK(desc.attenuationRadius == LocalLightComponent::DefaultAttenuationRadius);
    CHECK(desc.maxDrawDistance == 0.0f && desc.maxDistanceFadeRange == 0.0f);
    CHECK(desc.lightingChannels == 1u);
    CHECK(desc.direction.x == -1.0);
    CHECK(desc.tangent.z == 1.0);
    CHECK(added.lightUpdates.IsEmpty() && added.lightTransforms.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.scene->LiveLights() == 1);

    const auto set = [&](float intensity) noexcept {
        return IsTrue(rig.world->With<PointLightComponent>(
            light, [intensity](PointLightComponent& value) noexcept {
                return value.SetIntensity(intensity).IsOk();
            }));
    };
    const auto move = [&](double x) noexcept {
        return IsTrue(
            rig.world->With<PointLightComponent>(light, [x](PointLightComponent& value) noexcept {
                return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
            }));
    };

    // 세기만 바꾸면 값 교체(같은 id)다.
    REQUIRE(set(10.0f));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& brighter = frame.packets[0].changes;
    CHECK(brighter.lightAdds.IsEmpty() && brighter.lightRemoves.IsEmpty());
    REQUIRE(brighter.lightUpdates.Size() == 1);
    CHECK(brighter.lightUpdates[0].id == id);
    CHECK(Near(brighter.lightUpdates[0].desc.color.y, 10.0 * LegacyUnitlessScale));
    rig.connection->Commit(true);

    // 최대 거리와 fade 구간(Renderer 53.4절 FU4)도 값 교체다.
    REQUIRE(
        IsTrue(rig.world->With<PointLightComponent>(light, [](PointLightComponent& value) noexcept {
            return value.SetMaxDrawDistance(3000.0f).IsOk() &&
                   value.SetMaxDistanceFadeRange(500.0f).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.maxDrawDistance == 3000.0f);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.maxDistanceFadeRange == 500.0f);
    rig.connection->Commit(true);

    // 두 번 이동 → 변환 하나(마지막 위치). 거부되면 다시 실린다.
    REQUIRE(move(10.0));
    REQUIRE(move(30.0));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightTransforms.Size() == 1);
    CHECK(frame.packets[0].changes.lightTransforms[0].position.x == 30.0);
    CHECK(frame.packets[0].changes.lightUpdates.IsEmpty());
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightTransforms.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightTransforms.IsEmpty());
    rig.connection->Commit(true);

    // 값과 이동이 같은 프레임 → 값 교체 하나가 최종 위치를 담는다.
    REQUIRE(set(20.0f));
    REQUIRE(move(50.0));
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& both = frame.packets[0].changes;
    CHECK(both.lightTransforms.IsEmpty());
    REQUIRE(both.lightUpdates.Size() == 1);
    CHECK(both.lightUpdates[0].desc.position.x == 50.0);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightUpdates.IsEmpty() &&
          frame.packets[0].changes.lightTransforms.IsEmpty());
    rig.connection->Commit(true);

    // 세기 0 → 다시 만들기로 제거, 다시 켜면 새 generation 추가(같은 index — 제거가 먼저).
    REQUIRE(set(0.0f));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves[0] == id);
    CHECK(frame.packets[0].changes.lightAdds.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.scene->LiveLights() == 0);
    REQUIRE(set(5.0f));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightId again = frame.packets[0].changes.lightAdds[0].id;
    CHECK(again.slot.index == id.slot.index && again.slot.generation > id.slot.generation);
    rig.connection->Commit(true);

    REQUIRE(rig.world->DestroyComponent(light));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves[0] == again);
    rig.connection->Commit(true);
    CHECK(rig.scene->LiveLights() == 0);
}

// spot 원뿔(UE ClampedConeAngles → cos·역차), directional(−X 방향, source 반각 sin, 우선순위),
// rect(UE FRectLightSceneProxy — 색 ÷ (0.5 × 너비 × 높이), 반 크기, barn door cos·길이 —
// Renderer 32.14절 RS9e2b), 숨은 광원은 넣지 않고 보이게 하면 들어간다.
TEST(WorldIntegration_RenderSceneSendsSpotDirectionalAndRect) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle spot = rig.AddLight<SpotLightComponent>();
    const ObjectHandle sun = rig.AddLight<DirectionalLightComponent>();
    const ObjectHandle rect = rig.AddLight<RectLightComponent>();
    const ObjectHandle hidden = rig.AddLight<PointLightComponent>();
    REQUIRE(!spot.IsNull() && !sun.IsNull() && !rect.IsNull() && !hidden.IsNull());
    REQUIRE(rig.world->With<DirectionalLightComponent>(
        sun, [](DirectionalLightComponent& value) noexcept {
            (void)value.SetForwardShadingPriority(3);
            (void)value.SetEnableLightShaftOcclusion(true);
            (void)value.SetOcclusionMaskDarkness(0.25f);
            (void)value.SetLightShaftOverrideDirection(Vec3d(0.0, 0.0, -2.0));
            (void)value.SetEnableLightShaftBloom(true);
            (void)value.SetBloomTint(Color(255, 128, 0));
            (void)value.SetCastCloudShadows(true);
            (void)value.SetCloudShadowStrength(0.75f);
            (void)value.SetCloudShadowOnAtmosphereStrength(0.5f);
            (void)value.SetCloudShadowOnSurfaceStrength(0.25f);
            (void)value.SetCloudShadowDepthBias(-0.5f);
            (void)value.SetCloudShadowExtent(40.0f);
            (void)value.SetCloudShadowMapResolutionScale(2.0f);
            (void)value.SetCloudShadowRaySampleCountScale(0.5f);
            (void)value.SetCastShadowsOnClouds(true);
            (void)value.SetUseInsetShadowsForMovableObjects(false);
            (void)value.SetCastShadowsOnAtmosphere(true);
            (void)value.SetPerPixelAtmosphereTransmittance(true);
            (void)value.SetShadowDistanceFadeoutFraction(0.3f);
            (void)value.SetAffectTranslucentLighting(false);
            (void)value.SetCastRayTracedShadows(RayTracedShadowMode::Enabled);
            (void)value.SetRayTracedShadowSamples(4);
            (void)value.SetShadowSourceAngleFactor(2.0f);
        }));
    REQUIRE(rig.world->With<PointLightComponent>(
        hidden, [](PointLightComponent& value) noexcept { value.SetVisibility(false); }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.lightAdds.Size() == 3);
    CHECK(rig.scene->LiveLights() == 3);
    const render::RenderLightDesc* spotDesc = nullptr;
    const render::RenderLightDesc* sunDesc = nullptr;
    const render::RenderLightDesc* rectDesc = nullptr;
    for (const render::RenderLightAdd& entry : added.lightAdds) {
        if (entry.desc.kind == render::RenderLightKind::Spot) {
            spotDesc = &entry.desc;
        } else if (entry.desc.kind == render::RenderLightKind::Directional) {
            sunDesc = &entry.desc;
        } else if (entry.desc.kind == render::RenderLightKind::Rect) {
            rectDesc = &entry.desc;
        }
    }

    REQUIRE(spotDesc != nullptr && sunDesc != nullptr && rectDesc != nullptr);
    const double rectSize = RectLightComponent::DefaultSourceSize;
    CHECK(Near(rectDesc->sourceRadius, 0.5 * rectSize, 1e-6));
    CHECK(Near(rectDesc->sourceLength, 0.5 * rectSize, 1e-6));
    CHECK(rectDesc->falloffExponent == 0.0f);
    CHECK(Near(rectDesc->rectBarnCosAngle,
               math::Cos(math::DegreesToRadians(
                   static_cast<double>(RectLightComponent::MaxBarnDoorAngle))),
               1e-6));
    CHECK(Near(rectDesc->rectBarnLength, RectLightComponent::DefaultBarnDoorLength, 1e-6));
    CHECK(rectDesc->color.x > 0.0);
    const double cosOuter = math::Cos(
        math::DegreesToRadians(static_cast<double>(SpotLightComponent::DefaultOuterConeAngle)));
    CHECK(Near(spotDesc->cosOuterCone, cosOuter, 1e-5));
    CHECK(Near(spotDesc->invCosConeDifference, 1.0 / (1.0 - cosOuter), 1e-2));
    CHECK(sunDesc->direction.x == -1.0);
    CHECK(Near(sunDesc->sourceRadius,
               math::Sin(0.5 * math::DegreesToRadians(static_cast<double>(
                                   DirectionalLightComponent::DefaultLightSourceAngle))),
               1e-6));
    CHECK(sunDesc->forwardShadingPriority == 3);
    // 광선 축(Renderer 40.5g절 LS1): 덮어쓰기 방향은 정규화해 뒤집고(광원 쪽), tint는 sRGB →
    // 선형이다. 다른 광원은 덮어쓰기가 없다.
    CHECK(sunDesc->lightShaftOcclusion && sunDesc->occlusionMaskDarkness == 0.25f);
    CHECK(sunDesc->lightShaftOverrideToLight == Vec3d(0.0, 0.0, 1.0));
    CHECK(sunDesc->lightShaftBloom && sunDesc->bloomTint.x == 1.0 && sunDesc->bloomTint.z == 0.0);
    CHECK(Near(sunDesc->bloomTint.y, LinearColor::FromSRGB(Color(255, 128, 0)).g, 1e-6));
    CHECK(spotDesc->lightShaftOverrideToLight == Vec3d() && !spotDesc->lightShaftBloom);
    // 구름 그림자(Renderer 44.5d절 VC4)는 값 그대로다(km). 다른 광원은 기본값이다.
    CHECK(sunDesc->castCloudShadows && sunDesc->castShadowsOnClouds);
    CHECK(sunDesc->castShadowsOnAtmosphere && sunDesc->perPixelAtmosphereTransmittance);
    CHECK(sunDesc->cloudShadowStrength == 0.75f &&
          sunDesc->cloudShadowOnAtmosphereStrength == 0.5f);
    CHECK(sunDesc->cloudShadowOnSurfaceStrength == 0.25f && sunDesc->cloudShadowDepthBias == -0.5f);
    CHECK(sunDesc->cloudShadowExtent == 40.0f && sunDesc->cloudShadowMapResolutionScale == 2.0f);
    CHECK(sunDesc->cloudShadowRaySampleCountScale == 0.5f);
    // CSM 거리 fade 비율(Renderer 44.5d절 VC4b2)은 값 그대로다. 다른 광원은 기본값이다.
    CHECK(sunDesc->shadowDistanceFadeoutFraction == 0.3f &&
          spotDesc->shadowDistanceFadeoutFraction ==
              render::RenderLightDefaultShadowDistanceFadeoutFraction);
    CHECK(!sunDesc->insetShadowsForMovableObjects && spotDesc->insetShadowsForMovableObjects);
    CHECK(!spotDesc->castCloudShadows && spotDesc->cloudShadowExtent == 150.0f);
    CHECK(Near(sunDesc->color.x, DirectionalLightComponent::DefaultDirectionalIntensity));
    // 반투명 조명 볼륨 주입(Renderer 52.6절 TLV2)은 값 그대로다(기본 참).
    CHECK(!sunDesc->affectTranslucentLighting && spotDesc->affectTranslucentLighting);
    // 광선 추적 그림자(Docs/Design/RayScene 7장)도 그대로다. sourceRadius에는 배율이 없다(위에서
    // 봤다).
    CHECK(sunDesc->rayShadow == render::RenderRayShadowMode::Enabled &&
          sunDesc->rayShadowSamples == 4 && sunDesc->shadowSourceAngleFactor == 2.0f);
    CHECK(spotDesc->rayShadow == render::RenderRayShadowMode::UseProjectSetting &&
          spotDesc->rayShadowSamples == 1 && spotDesc->shadowSourceAngleFactor == 1.0f);
    rig.connection->Commit(true);

    REQUIRE(rig.world->With<PointLightComponent>(
        hidden, [](PointLightComponent& value) noexcept { value.SetVisibility(true); }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.kind == render::RenderLightKind::Point);
    rig.connection->Commit(true);
}

// sky light의 구름 sky AO 값(Renderer 44.5e절 VC5)을 그대로 옮긴다.
TEST(WorldIntegration_RenderSceneSkyLightCloudAo) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle sky = rig.AddLight<SkyLightComponent>();
    REQUIRE(!sky.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLight.cloudAmbientOcclusion);
    CHECK(frame.packets[0].changes.skyLight.cloudAmbientOcclusionExtentKm == 150.0f);
    rig.connection->Commit(true);

    REQUIRE(rig.world->With<SkyLightComponent>(sky, [](SkyLightComponent& value) noexcept {
        (void)value.SetCloudAmbientOcclusion(true);
        (void)value.SetCloudAmbientOcclusionStrength(0.75f);
        (void)value.SetCloudAmbientOcclusionExtent(40.0f);
        (void)value.SetCloudAmbientOcclusionMapResolutionScale(0.5f);
        (void)value.SetCloudAmbientOcclusionApertureScale(0.2f);
    }));
    REQUIRE(rig.Frame(frame));
    const render::RenderSkyLightDesc& desc = frame.packets[0].changes.skyLight;
    CHECK(frame.packets[0].changes.skyLightChanged && desc.cloudAmbientOcclusion);
    CHECK(desc.cloudAmbientOcclusionStrength == 0.75f);
    CHECK(desc.cloudAmbientOcclusionExtentKm == 40.0f);
    CHECK(desc.cloudAmbientOcclusionMapResolutionScale == 0.5f);
    CHECK(desc.cloudAmbientOcclusionApertureScale == 0.2f);
    rig.connection->Commit(true);
}

// sky light(UE FScene::SetSkyLight 쌓기): 가장 최근에 추가된 것을 보내고, 빼면 남은 것 중 마지막,
// 모두 빼면 끈다. 값 바뀜은 다시 보낸다.
TEST(WorldIntegration_RenderSceneSkyLightStack) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle first = rig.AddLight<SkyLightComponent>();
    REQUIRE(!first.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    CHECK(frame.packets[0].changes.skyLight.present);
    CHECK(Near(frame.packets[0].changes.skyLight.color.x, SkyLightComponent::DefaultSkyIntensity));
    CHECK(frame.packets[0].changes.lightAdds.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);

    const ObjectHandle second = rig.AddLight<SkyLightComponent>();
    REQUIRE(rig.world->With<SkyLightComponent>(
        second, [](SkyLightComponent& value) noexcept { (void)value.SetIntensity(4.0f); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    CHECK(Near(frame.packets[0].changes.skyLight.color.x, 4.0));
    rig.connection->Commit(true);

    // 값 바뀜은 다시 보낸다(받아들여지지 않으면 다음 packet에 다시).
    REQUIRE(rig.world->With<SkyLightComponent>(
        second, [](SkyLightComponent& value) noexcept { (void)value.SetIntensity(6.0f); }));
    REQUIRE(rig.Frame(frame));
    CHECK(Near(frame.packets[0].changes.skyLight.color.x, 6.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);

    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    CHECK(Near(frame.packets[0].changes.skyLight.color.x, SkyLightComponent::DefaultSkyIntensity));
    rig.connection->Commit(true);

    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    CHECK(!frame.packets[0].changes.skyLight.present);
    rig.connection->Commit(true);
}

// height fog(Renderer 28.2절 RS5a): 첫 안개를 UE 변환 값(밀도·falloff ÷ 1000, 높이 = 월드 Z)으로
// 보내고, 위치·값이 바뀌면 다시 보내며(받아들여지지 않으면 다음 packet에 다시), 빼면 끈다. 안개는
// 광원 목록에 들어가지 않는다. 볼륨 안개 설정은 그대로 전한다(렌더러가 Warning — 개정 226).
TEST(WorldIntegration_RenderSceneHeightFog) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle fog = rig.AddLight<HeightFogComponent>();
    REQUIRE(!fog.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.fogChanged && added.fog.present);
    CHECK(added.lightAdds.IsEmpty());
    CHECK(Near(added.fog.density[0], 0.02 / HeightFogComponent::DensityArtistScale, 1.0e-9));
    CHECK(Near(added.fog.heightFalloff[0], 0.2 / HeightFogComponent::DensityArtistScale, 1.0e-9));
    CHECK(Near(added.fog.height[0], 0.0));
    CHECK(!added.fog.volumetricFog);
    CHECK(added.fog.renderInMainPass && added.fog.visibleInReflectionCaptures &&
          added.fog.visibleInRealTimeSkyCaptures);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.fogChanged);
    rig.connection->Commit(true);

    REQUIRE(rig.world->With<HeightFogComponent>(fog, [](HeightFogComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, 300.0)).IsOk();
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.fogChanged);
    CHECK(Near(frame.packets[0].changes.fog.height[0], 300.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.fogChanged);
    rig.connection->Commit(true);

    REQUIRE(rig.world->With<HeightFogComponent>(fog, [](HeightFogComponent& value) noexcept {
        HeightFogSettings settings = value.Settings();
        settings.fogMaxOpacity = 0.5f;
        settings.enableVolumetricFog = true;
        // 볼륨 안개 값(Renderer 40.5a절 VF1): g는 ±0.99로 자르고, albedo는 sRGB decode, 발광은
        // × 1e-4, 원평면 = 시작 + 거리, fade 역수다.
        settings.volumetricFogScatteringDistribution = 1.5f;
        settings.volumetricFogAlbedo = Color(128, 255, 0);
        settings.volumetricFogEmissive = LinearColor(2.0f, 0.0f, 0.0f, 1.0f);
        settings.volumetricFogExtinctionScale = 3.0f;
        settings.volumetricFogStartDistance = 500.0f;
        settings.volumetricFogDistance = 4000.0f;
        settings.volumetricFogNearFadeInDistance = 200.0f;
        settings.overrideLightColorsWithFogInscatteringColors = true;
        return value.SetSettings(settings).IsOk();
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.fogChanged);
    CHECK(Near(frame.packets[0].changes.fog.maxOpacity, 0.5));
    CHECK(frame.packets[0].changes.fog.volumetricFog);
    const render::RenderHeightFogDesc& volumetric = frame.packets[0].changes.fog;
    CHECK(Near(volumetric.volumetricFogScatteringDistribution, 0.99, 1.0e-6));
    CHECK(
        Near(volumetric.volumetricFogAlbedo.x, LinearColor::FromSRGB(Color(128, 0, 0)).r, 1.0e-6) &&
        Near(volumetric.volumetricFogAlbedo.y, 1.0, 1.0e-6) &&
        Near(volumetric.volumetricFogAlbedo.z, 0.0, 1.0e-6));
    CHECK(Near(volumetric.volumetricFogEmissive.x, 2.0e-4, 1.0e-9));
    CHECK(Near(volumetric.volumetricFogExtinctionScale, 3.0));
    CHECK(Near(volumetric.volumetricFogDistance, 4500.0));
    CHECK(Near(volumetric.volumetricFogStartDistance, 500.0));
    CHECK(Near(volumetric.volumetricFogNearFadeInDistanceInv, 1.0 / 200.0, 1.0e-6));
    CHECK(volumetric.overrideLightColorsWithFogInscatteringColors);
    rig.connection->Commit(true);

    // 주 pass·반사 capture·실시간 capture 표시(Renderer 44.5f절 VC6c1·개정 451)는 하나씩 끈다.
    // holdout(Renderer 46.6절 HO3)은 셋째 판에서 켠다.
    for (uint32 hidden = 0; hidden < 3; ++hidden) {
        REQUIRE(
            rig.world->With<HeightFogComponent>(fog, [hidden](HeightFogComponent& value) noexcept {
                HeightFogSettings settings = value.Settings();
                settings.renderInMainPass = hidden != 0;
                settings.visibleInReflectionCaptures = hidden != 1;
                settings.visibleInRealTimeSkyCaptures = hidden != 2;
                settings.holdout = hidden == 2;
                return value.SetSettings(settings).IsOk();
            }));
        REQUIRE(rig.Frame(frame));
        CHECK(frame.packets[0].changes.fogChanged);
        const render::RenderHeightFogDesc& marked = frame.packets[0].changes.fog;
        CHECK(marked.renderInMainPass == (hidden != 0));
        CHECK(marked.visibleInReflectionCaptures == (hidden != 1));
        CHECK(marked.visibleInRealTimeSkyCaptures == (hidden != 2));
        CHECK(marked.holdout == (hidden == 2));
        rig.connection->Commit(true);
    }

    REQUIRE(rig.world->DestroyComponent(fog));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.fogChanged);
    CHECK(!frame.packets[0].changes.fog.present);
    rig.connection->Commit(true);
}

// Stationary Light Overlap 목록(Ignis 14.19.4절): 준 것만 보낸다. 같은 목록은 다시 보내지 않고,
// 받아들여지지 않으면 다음 packet에 다시 보내며, 빈 목록과 "없음"을 가린다. 연결 하나의 World
// 둘에서 섞이지 않고, 연결을 다시 붙이면 새 장면에 다시 보낸다.
TEST(WorldIntegration_RenderSceneStationaryLightOverlap) {
    SceneRig rig;
    REQUIRE((rig.Begin() && rig.AttachSecondWorld()));
    RenderSceneFrame frame;
    const auto changes = [&frame](const RenderSceneSubsystem& scene) noexcept {
        const render::SceneChangeList* found = nullptr;
        for (const render::RendererFramePacket& packet : frame.packets) {
            if (packet.scene == scene.SceneId()) {
                found = &packet.changes;
            }
        }

        return found;
    };
    const auto sends = [&](const RenderSceneSubsystem& scene) noexcept {
        const render::SceneChangeList* list = changes(scene);
        return list != nullptr && list->stationaryLightOverlapChanged;
    };
    REQUIRE(rig.Frame(frame));
    CHECK((!sends(*rig.scene) && !sends(*rig.secondScene)));
    rig.connection->Commit(true);

    render::RenderOverlapLight lights[2];
    lights[0].position = Vec3d(100.0, 0.0, 0.0);
    lights[0].attenuationRadius = 500.0;
    lights[0].shadowMapChannel = 2;
    lights[1].kind = render::RenderLightKind::Directional;
    const Span<const render::RenderOverlapLight> both(lights, 2);
    REQUIRE(rig.scene->SetStationaryLightOverlap(both));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(sends(*rig.scene));
        const render::SceneChangeList& sent = *changes(*rig.scene);
        CHECK(sent.hasStationaryLightOverlap);
        REQUIRE(sent.stationaryLightOverlap.Size() == 2);
        CHECK((sent.stationaryLightOverlap[0] == lights[0] &&
               sent.stationaryLightOverlap[1] == lights[1]));
        CHECK(!sends(*rig.secondScene));
        rig.connection->Commit(accepted);
    }

    REQUIRE(rig.scene->SetStationaryLightOverlap(both));
    REQUIRE(rig.Frame(frame));
    CHECK(!sends(*rig.scene));
    rig.connection->Commit(true);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(sends(*rig.scene));
    CHECK(changes(*rig.scene)->stationaryLightOverlap.Size() == 2);
    rig.connection->Commit(true);

    REQUIRE(rig.scene->SetStationaryLightOverlap({}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(sends(*rig.scene));
    CHECK((changes(*rig.scene)->hasStationaryLightOverlap &&
           changes(*rig.scene)->stationaryLightOverlap.IsEmpty()));
    rig.connection->Commit(true);

    rig.scene->ClearStationaryLightOverlap();
    rig.scene->ClearStationaryLightOverlap();
    REQUIRE(rig.Frame(frame));
    REQUIRE(sends(*rig.scene));
    CHECK(!changes(*rig.scene)->hasStationaryLightOverlap);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!sends(*rig.scene));
    rig.connection->Commit(true);
}

// sky atmosphere(Renderer 28.5절 RS5d): 가장 최근에 추가된 대기를 UE FAtmosphereSetup 변환 값으로
// 보내고(계수 = 색 × 배율, 밀도 지수 = −1/분포, 꼭대기 = 바닥 + 높이, 텐트 → 두 직선, 행성 중심),
// 변환 방식에 따라 위치가 바뀌면 다시 보내며, 빼면 앞의 것으로 돌아가고 모두 빼면 끈다.
// directional은 대기 태양 번호를 보낸다.
TEST(WorldIntegration_RenderSceneSkyAtmosphere) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle first = rig.AddLight<SkyAtmosphereComponent>();
    REQUIRE(!first.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.skyAtmosphereChanged && added.skyAtmosphere.present);
    CHECK(added.lightAdds.IsEmpty());
    const render::RenderSkyAtmosphereDesc& desc = added.skyAtmosphere;
    CHECK(Near(desc.bottomRadiusKm, 6360.0));
    CHECK(Near(desc.topRadiusKm, 6420.0));
    CHECK(Near(desc.rayleighScattering.z, SkyAtmosphereSettings::RayleighRawB, 1.0e-7));
    CHECK(Near(desc.rayleighScattering.x, SkyAtmosphereSettings::RayleighRawR, 1.0e-7));
    CHECK(Near(desc.rayleighDensityExpScale, -1.0 / 8.0, 1.0e-7));
    CHECK(Near(desc.mieExtinction.x, 0.003996 + 0.000444, 1.0e-7));
    CHECK(Near(desc.mieDensityExpScale, -1.0 / 1.2, 1.0e-6));
    CHECK(Near(desc.absorptionExtinction.y, SkyAtmosphereSettings::OzoneRawG, 1.0e-7));
    CHECK(Near(desc.absorptionDensity0LayerWidth, 25.0));
    CHECK(Near(desc.absorptionDensity0LinearTerm, 1.0 / 15.0, 1.0e-7));
    CHECK(Near(desc.absorptionDensity1ConstantTerm, 1.0 + 25.0 / 15.0, 1.0e-6));
    CHECK(Near(desc.planetCenterKm.z, -6360.0));
    // 지면 albedo는 sRGB 170 → 선형이다(≈ 0.402).
    CHECK(desc.groundAlbedo.x > 0.39 && desc.groundAlbedo.x < 0.41);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyAtmosphereChanged);
    rig.connection->Commit(true);

    // 행성 꼭대기를 컴포넌트에 두면 위치가 행성 중심을 옮긴다.
    REQUIRE(
        rig.world->With<SkyAtmosphereComponent>(first, [](SkyAtmosphereComponent& value) noexcept {
            SkyAtmosphereSettings settings = value.Settings();
            settings.transformMode = SkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
            return value.SetSettings(settings).IsOk() &&
                   value.SetRelativeLocation(Vec3d(0.0, 0.0, 100000.0)).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyAtmosphereChanged);
    CHECK(Near(frame.packets[0].changes.skyAtmosphere.planetCenterKm.z, -6359.0, 1.0e-9));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyAtmosphereChanged);
    rig.connection->Commit(true);

    // 둘째 대기가 들어오면 그것을 쓰고, 빼면 첫째로 돌아간다.
    const ObjectHandle second = rig.AddLight<SkyAtmosphereComponent>();
    REQUIRE(
        rig.world->With<SkyAtmosphereComponent>(second, [](SkyAtmosphereComponent& value) noexcept {
            SkyAtmosphereSettings settings = value.Settings();
            settings.bottomRadius = 1000.0f;
            return value.SetSettings(settings).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyAtmosphereChanged);
    CHECK(Near(frame.packets[0].changes.skyAtmosphere.bottomRadiusKm, 1000.0));
    rig.connection->Commit(true);
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(Near(frame.packets[0].changes.skyAtmosphere.bottomRadiusKm, 6360.0));
    rig.connection->Commit(true);
    REQUIRE(rig.world->DestroyComponent(first));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyAtmosphereChanged);
    CHECK(!frame.packets[0].changes.skyAtmosphere.present);
    rig.connection->Commit(true);

    // directional 대기 태양 번호다(기본 0, 끄면 −1).
    const ObjectHandle sun = rig.AddLight<DirectionalLightComponent>();
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.atmosphereSunLightIndex == 0);
    rig.connection->Commit(true);
    REQUIRE(rig.world->With<DirectionalLightComponent>(
        sun, [](DirectionalLightComponent& value) noexcept {
            return value.SetAtmosphereSunLight(false).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.atmosphereSunLightIndex ==
          render::RenderNoAtmosphereSunLight);
    rig.connection->Commit(true);
}

// 연결 없이 만든 광원·안개·대기는 장면 handle이 없고, 연결이 늦게 붙으면 다시 만들어 들어간다
// (Renderer 28.6절 RS5e — 늦은 연결은 Render 상태 컴포넌트를 모두 다시 표시한다).
TEST(WorldIntegration_RenderSceneLateConnectionAddsLights) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(rig.scene->AttachConnection(nullptr));
    const ObjectHandle light = rig.AddLight<PointLightComponent>();
    REQUIRE(!light.IsNull());
    REQUIRE(!rig.AddLight<HeightFogComponent>().IsNull());
    REQUIRE(!rig.AddLight<SkyAtmosphereComponent>().IsNull());
    CHECK(!IsTrue(rig.world->With<PointLightComponent>(
        light, [](PointLightComponent& value) noexcept { return value.HasRenderLight(); })));
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.fogChanged && frame.packets[0].changes.fog.present);
    CHECK(frame.packets[0].changes.skyAtmosphereChanged &&
          frame.packets[0].changes.skyAtmosphere.present);
    rig.connection->Commit(true);
    CHECK(IsTrue(rig.world->With<PointLightComponent>(
        light, [](PointLightComponent& value) noexcept { return value.HasRenderLight(); })));
}

// 추가 조건 경계(리뷰 반영): 감쇠 반경 0은 장면에서 빠지고 다시 키우면 새로 들어간다. EV 단위는
// 0 이하 세기도 넣고(UE), EV에서 다른 단위로 바꾸면 세기가 0으로 clamp되어 빠진다.
TEST(WorldIntegration_RenderSceneLightAddConditionBoundaries) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle light = rig.AddLight<PointLightComponent>();
    REQUIRE(!light.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    rig.connection->Commit(true);
    const auto apply = [&](auto&& change) noexcept {
        return IsTrue(rig.world->With<PointLightComponent>(
            light, [&](PointLightComponent& value) noexcept { return change(value).IsOk(); }));
    };

    REQUIRE(apply(
        [](PointLightComponent& value) noexcept { return value.SetAttenuationRadius(0.0f); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(apply(
        [](PointLightComponent& value) noexcept { return value.SetAttenuationRadius(100.0f); }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.attenuationRadius == 100.0);
    rig.connection->Commit(true);

    // EV로 바꾸고 세기 −2(EV는 0 이하도 유효 — 값 교체만), 그다음 Candelas면 0으로 clamp되어
    // 빠진다.
    REQUIRE(apply([](PointLightComponent& value) noexcept {
        return value.SetIntensityUnits(LightUnits::EV);
    }));
    REQUIRE(apply([](PointLightComponent& value) noexcept { return value.SetIntensity(-2.0f); }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    CHECK(frame.packets[0].changes.lightUpdates.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(apply([](PointLightComponent& value) noexcept {
        return value.SetIntensityUnits(LightUnits::Candelas);
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds.IsEmpty());
    rig.connection->Commit(true);
    // 세기 0인 비EV 광원을 EV로 바꾸면 다시 들어간다.
    REQUIRE(apply([](PointLightComponent& value) noexcept {
        return value.SetIntensityUnits(LightUnits::EV);
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightAdds.Size() == 1);
    rig.connection->Commit(true);
}

// BuildFrame~Commit 사이에 생긴 값 바뀜을 잃지 않는다(리뷰 반영). 같은 프레임의 제거와 새 추가가
// 한 packet에 실리고, 그 packet이 거부되면 둘 다 다시 실린다(컴포넌트 제거는 Tick에서 되므로 새
// 광원이 먼저 id를 받는다 — index 재사용은 RenderSceneSendsPointLight가 본다).
TEST(WorldIntegration_RenderSceneLightChangesAcrossCommit) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle first = rig.AddLight<PointLightComponent>();
    REQUIRE(!first.IsNull());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightId id = frame.packets[0].changes.lightAdds[0].id;
    // 실은 뒤 Commit 전에 세기를 바꾼다 — 다음 packet에 값 교체가 남아야 한다.
    REQUIRE(rig.world->With<PointLightComponent>(
        first, [](PointLightComponent& value) noexcept { (void)value.SetIntensity(7.0f); }));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].id == id);
    rig.connection->Commit(true);

    REQUIRE(rig.world->DestroyComponent(first));
    const ObjectHandle second = rig.AddLight<PointLightComponent>();
    REQUIRE(!second.IsNull());
    for (int attempt = 0; attempt < 2; ++attempt) {
        REQUIRE(rig.Frame(frame));
        const render::SceneChangeList& swapped = frame.packets[0].changes;
        REQUIRE(swapped.lightRemoves.Size() == 1 && swapped.lightAdds.Size() == 1);
        CHECK(swapped.lightRemoves[0] == id);
        CHECK(!(swapped.lightAdds[0].id == id));
        rig.connection->Commit(attempt == 1);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty() &&
          frame.packets[0].changes.lightAdds.IsEmpty());
    rig.connection->Commit(true);
}

// desc 세부(리뷰 반영): 회전·비균등 scale 광원의 direction은 단위이고 tangent는 그에 수직이다.
// spot inner == outer는 최소 간격으로 역차가 유한하다. lighting channel은 비트다. 연결을 떼었다
// 다시 붙이면 광원이 새 장면에 다시 들어간다.
TEST(WorldIntegration_RenderSceneLightDescDetailsAndReattach) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle spot = rig.AddLight<SpotLightComponent>();
    REQUIRE(!spot.IsNull());
    REQUIRE(rig.world->With<SpotLightComponent>(spot, [](SpotLightComponent& value) noexcept {
        (void)value.SetRelativeRotation(Rotator<double>(30.0, 45.0, 10.0).ToQuaternion());
        (void)value.SetRelativeScale(Vec3d(2.0, 0.5, 3.0));
        (void)value.SetInnerConeAngle(30.0f);
        (void)value.SetOuterConeAngle(30.0f);
        LightingChannels channels;
        channels.channel0 = true;
        channels.channel2 = true;
        (void)value.SetLightingChannels(channels);
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightDesc& desc = frame.packets[0].changes.lightAdds[0].desc;
    CHECK(Near(desc.direction.Length(), 1.0, 1e-9));
    CHECK(Near(desc.tangent.Length(), 1.0, 1e-9));
    CHECK(Near(Dot(desc.direction, desc.tangent), 0.0, 1e-9));
    CHECK(math::IsFinite(desc.invCosConeDifference) && desc.invCosConeDifference > 0.0f);
    CHECK(desc.cosOuterCone < math::Cos(math::DegreesToRadians(30.0f)));
    CHECK(desc.lightingChannels == 5u);
    rig.connection->Commit(true);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.scene->LiveLights() == 0);
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds.Size() == 1);
    rig.connection->Commit(true);
    CHECK(rig.scene->LiveLights() == 1);
}

// 컴포넌트가 받지만 렌더러 범위를 벗어난 그림자·source 값은 맞춰서 보낸다(광원째 거부되지 않게 —
// Docs/Design/EngineRuntime 24.2.9절). 해상도 배율 0은 그림자 없음이다.
TEST(WorldIntegration_RenderSceneLightClampsToTheRendererRange) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle point = rig.AddLight<PointLightComponent>();
    REQUIRE(!point.IsNull());
    REQUIRE(
        IsTrue(rig.world->With<PointLightComponent>(point, [](PointLightComponent& value) noexcept {
            return value.SetShadowBias(render::RenderLightMaxShadowBias * 5.0f).IsOk() &&
                   value.SetShadowSlopeBias(-1.0f).IsOk() && value.SetShadowSharpen(3.0f).IsOk() &&
                   value.SetShadowResolutionScale(0.0f).IsOk();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    {
        const render::RenderLightDesc& desc = frame.packets[0].changes.lightAdds[0].desc;
        CHECK(desc.shadowBias == render::RenderLightMaxShadowBias);
        CHECK(desc.shadowSlopeBias == 0.0f);
        CHECK(desc.shadowSharpen == 1.0f);
        CHECK(!desc.castShadows && desc.shadowResolutionScale > 0.0f);
    }

    rig.connection->Commit(true);

    // 배율을 되돌리면 그림자도 돌아온다.
    REQUIRE(
        IsTrue(rig.world->With<PointLightComponent>(point, [](PointLightComponent& value) noexcept {
            return value.SetShadowResolutionScale(0.5f).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.castShadows);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.shadowResolutionScale == 0.5f);
    rig.connection->Commit(true);

    const ObjectHandle sun = rig.AddLight<DirectionalLightComponent>();
    REQUIRE(!sun.IsNull());
    REQUIRE(IsTrue(rig.world->With<DirectionalLightComponent>(
        sun, [](DirectionalLightComponent& value) noexcept {
            return value.SetLightSourceAngle(400.0f).IsOk() &&
                   value.SetLightSourceSoftAngle(400.0f).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.sourceRadius == 0.0f);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.softSourceRadius == 0.0f);
    rig.connection->Commit(true);
}

// 반사 capture(Renderer 30.3절 RS7b1): Sphere·Box는 광원 목록이 아니라 capture 목록으로 UE
// FReflectionCaptureProxy 값(위치·offset·영향 반경·밝기, Box는 이동 없는 변환의 역·scale·전환
// 거리)과 실행 중 capture 값을 보내고, 움직이거나 값이 바뀌면 값 교체(받아들여지지 않으면 다음
// packet에 다시), 빼면 제거다. 다시 찍기 요청은 따로 간다(53.9절). Plane은 보내지 않는다.
TEST(WorldIntegration_RenderSceneReflectionCaptures) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle sphere = rig.AddLight<SphereReflectionCaptureComponent>();
    const ObjectHandle box = rig.AddLight<BoxReflectionCaptureComponent>();
    const ObjectHandle plane = rig.AddLight<PlaneReflectionCaptureComponent>();
    REQUIRE(!sphere.IsNull() && !box.IsNull() && !plane.IsNull());
    REQUIRE(rig.world->With<SphereReflectionCaptureComponent>(
        sphere, [](SphereReflectionCaptureComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(100.0, 200.0, 300.0)).IsOk() &&
                   value.SetCaptureOffset(Vec3d(0.0, 0.0, 50.0)).IsOk() &&
                   value.SetBrightness(2.0f).IsOk();
        }));
    // 렌더러가 아직 모르는 capture의 다시 찍기 요청은 버린다(들어가면 어차피 찍는다).
    REQUIRE(rig.world->With<SphereReflectionCaptureComponent>(
        sphere, [](SphereReflectionCaptureComponent& value) noexcept {
            value.RefreshCapture();
            return true;
        }));
    REQUIRE(rig.world->With<BoxReflectionCaptureComponent>(
        box, [](BoxReflectionCaptureComponent& value) noexcept {
            return value.SetRelativeScale(Vec3d(300.0, 100.0, 50.0)).IsOk() &&
                   value.SetRelativeRotation(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()).IsOk();
        }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& added = frame.packets[0].changes;
    CHECK(added.lightAdds.IsEmpty());
    REQUIRE(added.reflectionCaptureAdds.Size() == 2);
    CHECK(added.reflectionCaptureRefreshes.IsEmpty());
    const render::RenderReflectionCaptureDesc* sphereDesc = nullptr;
    const render::RenderReflectionCaptureDesc* boxDesc = nullptr;
    for (const render::RenderReflectionCaptureAdd& entry : added.reflectionCaptureAdds) {
        (entry.desc.shape == render::RenderReflectionCaptureShape::Box ? boxDesc : sphereDesc) =
            &entry.desc;
    }

    REQUIRE(sphereDesc != nullptr && boxDesc != nullptr);
    CHECK(Near(sphereDesc->position.x, 100.0) && Near(sphereDesc->position.z, 300.0));
    CHECK(Near(sphereDesc->captureOffset.z, 50.0) && Near(sphereDesc->brightness, 2.0));
    CHECK(Near(sphereDesc->influenceRadius,
               SphereReflectionCaptureComponent::DefaultInfluenceRadius));
    CHECK(Near(boxDesc->influenceRadius, Vec3d(300.0, 100.0, 50.0).Length(), 1e-9));
    CHECK(Near(boxDesc->boxScales.x, 300.0, 1e-9) && Near(boxDesc->boxScales.z, 50.0, 1e-9));
    CHECK(Near(boxDesc->boxTransitionDistance,
               BoxReflectionCaptureComponent::DefaultBoxTransitionDistance));
    // 상자 공간 (1, 0, 0)의 world 변위(scale 300 × yaw 30°)를 worldToBox가 되돌린다.
    const double yaw = math::DegreesToRadians(30.0);
    const Vec3d edge(300.0 * math::Cos(yaw), 300.0 * math::Sin(yaw), 0.0);
    const Vec3d local = boxDesc->worldToBox.TransformVector(edge);
    CHECK(Near(local.x, 1.0, 1e-9) && Near(local.y, 0.0, 1e-9) && Near(local.z, 0.0, 1e-9));
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureAdds.IsEmpty() &&
          frame.packets[0].changes.reflectionCaptureUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 움직이면 값 교체다(거부되면 다음 packet에 다시).
    REQUIRE(rig.world->With<SphereReflectionCaptureComponent>(
        sphere, [](SphereReflectionCaptureComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(-50.0, 0.0, 10.0)).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureUpdates.Size() == 1);
    CHECK(Near(frame.packets[0].changes.reflectionCaptureUpdates[0].desc.position.x, -50.0));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureUpdates.Size() == 1);
    rig.connection->Commit(true);

    // 값 setter도 값 교체다. 항목을 지우고 다시 넣으면 반사가 잠깐 사라진다.
    REQUIRE(rig.world->With<SphereReflectionCaptureComponent>(
        sphere, [](SphereReflectionCaptureComponent& value) noexcept {
            return value.SetBrightness(3.0f).IsOk();
        }));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureAdds.IsEmpty() &&
          frame.packets[0].changes.reflectionCaptureRemoves.IsEmpty() &&
          frame.packets[0].changes.reflectionCaptureRefreshes.IsEmpty());
    REQUIRE(frame.packets[0].changes.reflectionCaptureUpdates.Size() == 1);
    CHECK(Near(frame.packets[0].changes.reflectionCaptureUpdates[0].desc.brightness, 3.0));
    rig.connection->Commit(true);

    // 다시 찍기 요청은 한 번 가고, 거부되면 다음 packet에 다시 간다. 그 사이의 요청은 합친다.
    REQUIRE(rig.world->With<SphereReflectionCaptureComponent>(
        sphere, [](SphereReflectionCaptureComponent& value) noexcept {
            value.RefreshCapture(false, true);
            return true;
        }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureRefreshes.Size() == 1);
    CHECK(frame.packets[0].changes.reflectionCaptureRefreshes[0].smoothBlend &&
          !frame.packets[0].changes.reflectionCaptureRefreshes[0].immediate);
    CHECK(frame.packets[0].changes.reflectionCaptureUpdates.IsEmpty());
    rig.connection->Commit(false);
    rig.scene->RefreshReflectionCaptures(true);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureRefreshes.Size() == 2);
    uint32 smooth = 0;
    for (const render::RenderReflectionCaptureRefresh& refresh :
         frame.packets[0].changes.reflectionCaptureRefreshes) {
        CHECK(refresh.immediate);
        smooth += refresh.smoothBlend ? 1u : 0u;
    }

    CHECK(smooth == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureRefreshes.IsEmpty());
    rig.connection->Commit(true);

    // 빼면 capture 제거다(광원 제거 목록이 아니다).
    REQUIRE(rig.world->DestroyComponent(sphere));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureRemoves.Size() == 1);
    CHECK(frame.packets[0].changes.lightRemoves.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureRemoves.IsEmpty());
    rig.connection->Commit(true);
}

// 반사 capture 액터(UE ASphereReflectionCapture — 컴포넌트 기본 Static)를 spawn하면 capture 하나가
// 간다 (Renderer 30.3절 RS7b4 — 기본 맵 경로).
TEST(WorldIntegration_RenderSceneReflectionCaptureActor) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    Transform at = Transform::Identity();
    at.translation = Vec3d(200.0, 0.0, 40.0);
    auto spawned = rig.world->SpawnActor<SphereReflectionCapture>(SpawnParams::At(at));
    REQUIRE(spawned.IsOk());
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureAdds.Size() == 1);
    CHECK(Near(frame.packets[0].changes.reflectionCaptureAdds[0].desc.position.x, 200.0));
    CHECK(Near(frame.packets[0].changes.reflectionCaptureAdds[0].desc.influenceRadius,
               SphereReflectionCaptureComponent::DefaultInfluenceRadius));
    rig.connection->Commit(true);
}

// 지정 cube sky light(Renderer 30.3절 RS7b5a): cube가 없으면 Warning 한 번 뒤 null cube로 보내고,
// 텍스처가 올라오는 동안은 보내지 않으며(적재 중으로 센다), Ready인 TextureCube면 handle·각도를
// 보낸다. cube가 아닌 텍스처로 바꾸면 Warning 뒤 null cube로 보내고, 렌더러가 쥔 옛 cube는 그
// packet이 받아들여진 뒤 lane 표지가 도달해야 놓는다.
TEST(WorldIntegration_RenderSceneSkyLightCubemap) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle sky = rig.AddLight<SkyLightComponent>();
    REQUIRE(!sky.IsNull());
    REQUIRE(IsTrue(rig.world->With<SkyLightComponent>(sky, [](SkyLightComponent& value) noexcept {
        return value.SetSourceType(SkyLightSourceType::SpecifiedCubemap).IsOk() &&
               value.SetSourceCubemapAngle(90.0f).IsOk();
    })));
    const auto setCubemap = [&rig, sky](AssetId asset) noexcept {
        return IsTrue(rig.world->With<SkyLightComponent>(
            sky, [&rig, asset](SkyLightComponent& value) noexcept {
                SoftObjectRef<Object> cubemap(rig.allocator);
                return cubemap.TryAssign(asset, {}).IsOk() && value.SetCubemap(cubemap).IsOk();
            }));
    };

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    const render::SceneChangeList& empty = frame.packets[0].changes;
    CHECK(empty.skyLightChanged && empty.skyLight.present);
    CHECK(empty.skyLight.source == render::RenderSkyLightSource::SpecifiedCubemap);
    CHECK(empty.skyLight.cubemap.IsNull() && warnings.count == 1);
    rig.connection->Commit(true);

    // 올라오는 중: 보내지 않고 적재 중으로 센다.
    REQUIRE(setCubemap(CubeAsset));
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged && frame.packets[0].changes.pendingLoads == 1);
    CHECK(rig.resources.Find(CubeAsset) != nullptr && rig.resources.Find(CubeAsset)->users == 1);
    rig.connection->Commit(true);

    // Uploading handle은 렌더 lane에서 아직 만들어지는 중이라 보내지 않는다.
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Uploading;
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged && frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);

    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& ready = frame.packets[0].changes;
    CHECK(ready.skyLightChanged && ready.pendingLoads == 0);
    CHECK(ready.skyLight.cubemap.slot == rig.resources.TextureSlot(CubeAsset));
    CHECK(Near(ready.skyLight.sourceCubemapAngle, 90.0) && ready.skyLight.cubemapMips == 2);
    // 거부되면 다시 보낸다(아직 렌더러가 쥔 cube가 아니다).
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged &&
          frame.packets[0].changes.skyLight.cubemap.slot == rig.resources.TextureSlot(CubeAsset));
    rig.connection->Commit(true);
    // 자원 요청은 연결 항목 하나다(컴포넌트 값·렌더러가 쥔 것은 연결의 사용자 수).
    CHECK(rig.resources.Find(CubeAsset)->users == 1 && rig.connection->LiveTextures() == 1);
    REQUIRE(rig.Frame(frame));
    CHECK(!frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);

    // cube가 아닌 텍스처: Warning 뒤 null cube로 보낸다. 옛 cube는 그 packet 뒤 표지에서 놓인다.
    FakeResources::Entry& flat = rig.resources.Ensure(FlatAsset);
    flat.textureState = TextureRenderState::Ready;
    flat.dimension = graphics::TextureDimension::Texture2D;
    REQUIRE(setCubemap(FlatAsset));
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    CHECK(frame.packets[0].changes.skyLightChanged &&
          frame.packets[0].changes.skyLight.cubemap.IsNull());
    // 컴포넌트는 Flat으로 바뀌었어도 렌더러가 쥔 Cube는 아직 놓지 않는다.
    CHECK(warnings.count == 2 && rig.connection->PendingReleases() == 0);
    CHECK(rig.connection->LiveTextures() == 2);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 1 && rig.resources.Find(CubeAsset)->users == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(CubeAsset)->users == 0 &&
          rig.resources.Find(CubeAsset)->releases == 1);
    rig.connection->Commit(true);

    // GPU mip이 없는 Ready cube도 쓸 수 없다(렌더러 import 선언이 0이 된다 — Warning 뒤 null).
    FakeResources::Entry& noMip = rig.resources.Ensure(NoMipCubeAsset);
    noMip.textureState = TextureRenderState::Ready;
    noMip.textureMips = 1;
    noMip.textureBaseMip = 1;
    REQUIRE(setCubemap(NoMipCubeAsset));
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    CHECK(warnings.count == 3);
    CHECK(!frame.packets[0].changes.skyLightChanged ||
          frame.packets[0].changes.skyLight.cubemap.IsNull());
    rig.connection->Commit(true);
    REQUIRE(setCubemap(FlatAsset));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(NoMipCubeAsset)->users == 0);

    // 빼면 sky를 끄고 남은 텍스처 사용자도 놓는다.
    REQUIRE(rig.world->DestroyComponent(sky));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged && !frame.packets[0].changes.skyLight.present);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(FlatAsset)->users == 0 && rig.connection->LiveTextures() == 0);
    rig.connection->Commit(true);
    (void)logs.Pump();
    // 빈 cube·Flat·mip 없는 cube·Flat으로 되돌림이 하나씩이다.
    CHECK(warnings.count == 4);
}

// rect source texture(Renderer 32.14.5절 RS9e2c): 텍스처가 올라오는 동안 rect 추가를 미루고(적재
// 중으로 센다), Ready인 Texture2D면 handle·GPU mip 수·논리 크기·swizzle·scale/offset을 싣는다.
// Texture2D가 아닌 텍스처로 바꾸면 Warning 뒤 텍스처 없이 보내고, 옛 텍스처는 그 packet이
// 받아들여진 뒤 lane 표지가 도달해야 놓는다. [0, 1] 밖 scale·offset은 setter가 거부한다.
TEST(WorldIntegration_RenderSceneRectLightSourceTexture) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    SceneRig rig;
    REQUIRE(rig.Begin());
    FakeResources::Entry& flat = rig.resources.Ensure(FlatAsset);
    flat.dimension = graphics::TextureDimension::Texture2D;
    flat.textureWidth = 64;
    flat.textureHeight = 32;
    flat.textureSwizzle.alpha = graphics::SwizzleSource::One;
    const ObjectHandle rect = rig.AddLight<RectLightComponent>();
    REQUIRE(!rect.IsNull());
    const auto setTexture = [&rig, rect](AssetId asset) noexcept {
        return IsTrue(rig.world->With<RectLightComponent>(
            rect, [&rig, asset](RectLightComponent& value) noexcept {
                SoftObjectRef<Object> texture(rig.allocator);
                return texture.TryAssign(asset, {}).IsOk() &&
                       value.SetSourceTexture(texture).IsOk();
            }));
    };

    REQUIRE(
        IsTrue(rig.world->With<RectLightComponent>(rect, [](RectLightComponent& value) noexcept {
            return !value.SetSourceTextureScale(Vec2{1.5f, 0.5f}).IsOk() &&
                   !value.SetSourceTextureOffset(Vec2{0.5f, -0.25f}).IsOk() &&
                   value.SetSourceTextureScale(Vec2{0.5f, 0.25f}).IsOk() &&
                   value.SetSourceTextureOffset(Vec2{0.5f, 0.75f}).IsOk();
        })));
    REQUIRE(setTexture(FlatAsset));

    // 올라오는 중: rect를 보내지 않고 적재 중으로 센다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightAdds.Size() == 0 &&
          frame.packets[0].changes.pendingLoads == 1);
    CHECK(rig.resources.Find(FlatAsset)->users == 1);
    rig.connection->Commit(true);

    // 셰이더가 크기와 mip 수를 광원 값에서 읽는다. 꼬리만 올라왔으면 더 기다린다.
    CHECK(flat.streamedUsers == 0);
    flat.textureState = TextureRenderState::Ready;
    flat.textureTailOnly = true;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightAdds.Size() == 0 &&
          frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);

    flat.textureTailOnly = false;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& ready = frame.packets[0].changes;
    REQUIRE(ready.lightAdds.Size() == 1);
    CHECK(ready.pendingLoads == 0);
    const render::RenderLightDesc& added = ready.lightAdds[0].desc;
    CHECK(added.kind == render::RenderLightKind::Rect);
    CHECK(added.rectSourceTexture.slot == rig.resources.TextureSlot(FlatAsset));
    // GPU mip 수 = 쿠킹 mip 3 − 건너뛴 1이다.
    CHECK(added.rectSourceTextureMips == 2);
    CHECK(added.rectSourceTextureSize[0] == 64 && added.rectSourceTextureSize[1] == 32);
    CHECK(added.rectSourceTextureSwizzle == flat.textureSwizzle);
    CHECK(added.rectSourceTextureScaleOffset[0] == 0.5f &&
          added.rectSourceTextureScaleOffset[1] == 0.25f &&
          added.rectSourceTextureScaleOffset[2] == 0.5f &&
          added.rectSourceTextureScaleOffset[3] == 0.75f);
    rig.connection->Commit(true);
    CHECK(rig.connection->LiveTextures() == 1);

    // Texture2D가 아닌 텍스처: Warning 뒤 텍스처 없이 값을 바꾼다. 옛 텍스처는 그 packet 뒤
    // 표지에서 놓인다.
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    REQUIRE(setTexture(CubeAsset));
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.rectSourceTexture.IsNull());
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.rectSourceTextureMips == 0);
    CHECK(warnings.count == 1 && rig.connection->PendingReleases() == 0);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 1 && rig.resources.Find(FlatAsset)->users == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(FlatAsset)->users == 0 &&
          rig.resources.Find(FlatAsset)->releases == 1);
    rig.connection->Commit(true);

    // 빼면 남은 텍스처 사용자도 놓는다.
    REQUIRE(rig.world->DestroyComponent(rect));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(CubeAsset)->users == 0 && rig.connection->LiveTextures() == 0);
    rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 1);
}

// IES light profile(Renderer 32.14.6절 RS9e3): profile이 올라오는 동안 광원 추가를 미루고(적재
// 중으로 센다), Ready TextureLightProfile이면 handle·GPU mip 수를 싣고 그 밝기 값으로 색을
// 계산한다(UE ComputeLightBrightness — useIesBrightness 끄면 multiplier만). TextureLightProfile이
// 아닌 2D는 Warning 뒤 IES 없이 보내고, rect는 source texture와 IES를 함께 싣는다. 빼면 둘 다
// 놓는다.
TEST(WorldIntegration_RenderSceneLightIesProfile) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    SceneRig rig;
    REQUIRE(rig.Begin());
    FakeResources::Entry& profile = rig.resources.Ensure(ProfileAsset);
    profile.dimension = graphics::TextureDimension::Texture2D;
    profile.lightProfile = true;
    profile.lightProfileBrightness = 300.0f;
    profile.lightProfileTextureMultiplier = 1.0f;
    FakeResources::Entry& second = rig.resources.Ensure(SecondProfileAsset);
    second.dimension = graphics::TextureDimension::Texture2D;
    second.textureState = TextureRenderState::Ready;
    second.lightProfile = true;
    second.lightProfileBrightness = 50.0f;
    second.lightProfileTextureMultiplier = 0.5f;
    FakeResources::Entry& flat = rig.resources.Ensure(FlatAsset);
    flat.dimension = graphics::TextureDimension::Texture2D;
    flat.textureState = TextureRenderState::Ready;

    const ObjectHandle plain = rig.AddLight<PointLightComponent>();
    const ObjectHandle shaped = rig.AddLight<PointLightComponent>();
    REQUIRE(!plain.IsNull() && !shaped.IsNull());
    const auto setProfile = [&rig](ObjectHandle light, AssetId asset) noexcept {
        return IsTrue(
            rig.world->With<LightComponent>(light, [&rig, asset](LightComponent& value) noexcept {
                SoftObjectRef<Object> texture(rig.allocator);
                return texture.TryAssign(asset, {}).IsOk() && value.SetIesTexture(texture).IsOk();
            }));
    };
    REQUIRE(setProfile(shaped, ProfileAsset));

    // 올라오는 중: IES 광원만 미룬다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    CHECK(frame.packets[0].changes.lightAdds[0].desc.iesTexture.IsNull());
    const double plainRed = frame.packets[0].changes.lightAdds[0].desc.color.x;
    CHECK(frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);

    // Ready: handle·mip, useIesBrightness가 꺼져 있으면 multiplier 1이라 색이 같다.
    profile.textureState = TextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightDesc& added = frame.packets[0].changes.lightAdds[0].desc;
    CHECK(added.iesTexture.slot == rig.resources.TextureSlot(ProfileAsset));
    CHECK(added.iesTextureMips == 2);
    CHECK(Near(added.color.x, plainRed, 1e-6 * plainRed));
    rig.connection->Commit(true);

    // profile 밝기를 쓰면 기본 밝기가 300(× 단위 변환 그대로)이다 — 기본 세기 대비 비율.
    float intensity = 0.0f;
    REQUIRE(IsTrue(rig.world->With<PointLightComponent>(
        shaped, [&intensity](PointLightComponent& value) noexcept {
            intensity = value.Intensity();
            return value.SetUseIesBrightness(true).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(Near(frame.packets[0].changes.lightUpdates[0].desc.color.x,
               plainRed * 300.0 / static_cast<double>(intensity), 1e-5 * plainRed));
    rig.connection->Commit(true);

    // TextureLightProfile이 아닌 2D: Warning 뒤 IES 없이(밝기도 IES 없음) 보낸다. 옛 profile은
    // 받아들여진 뒤 표지에서 놓인다.
    REQUIRE(setProfile(shaped, FlatAsset));
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.iesTexture.IsNull());
    CHECK(Near(frame.packets[0].changes.lightUpdates[0].desc.color.x, plainRed, 1e-6 * plainRed));
    CHECK(warnings.count == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(ProfileAsset)->users == 0 &&
          rig.resources.Find(ProfileAsset)->releases == 1);
    rig.connection->Commit(true);

    // rect: source texture와 IES를 함께 싣는다(밝기 끔 — multiplier 0.5가 색을 반으로).
    const ObjectHandle rect = rig.AddLight<RectLightComponent>();
    const ObjectHandle plainRect = rig.AddLight<RectLightComponent>();
    REQUIRE(!rect.IsNull() && !plainRect.IsNull());
    REQUIRE(setProfile(rect, SecondProfileAsset));
    REQUIRE(IsTrue(
        rig.world->With<RectLightComponent>(rect, [&rig](RectLightComponent& value) noexcept {
            SoftObjectRef<Object> texture(rig.allocator);
            return texture.TryAssign(FlatAsset, {}).IsOk() &&
                   value.SetSourceTexture(texture).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 2);
    const render::RenderLightDesc* both = nullptr;
    const render::RenderLightDesc* none = nullptr;
    for (const render::RenderLightAdd& entry : frame.packets[0].changes.lightAdds) {
        (entry.desc.iesTexture.IsNull() ? none : both) = &entry.desc;
    }

    REQUIRE(both != nullptr && none != nullptr);
    CHECK(both->iesTexture.slot == rig.resources.TextureSlot(SecondProfileAsset));
    CHECK(both->rectSourceTexture.slot == rig.resources.TextureSlot(FlatAsset));
    CHECK(Near(both->color.x, 0.5 * none->color.x, 1e-6 * none->color.x));
    rig.connection->Commit(true);

    // 빼면 남은 텍스처 사용자도 놓는다.
    REQUIRE(rig.world->DestroyComponent(rect));
    REQUIRE(rig.world->DestroyComponent(shaped));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 2);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(SecondProfileAsset)->users == 0 &&
          rig.resources.Find(FlatAsset)->users == 0 && rig.connection->LiveTextures() == 0);
    rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 1);
}

// 광원 함수(Renderer 32.14.7절 RS9e4): 머티리얼이 올라오는 동안 광원 추가를 미루고(적재 중으로
// 센다), Ready면 렌더러 id와 축척·fade·끈 밝기·rect cone tan을 싣는다. 실패한 머티리얼은 Warning
// 뒤 광원 함수 없이 보내고, 옛 머티리얼은 받아들여진 뒤 놓으며, 빼면 남은 사용자도 놓는다.
TEST(WorldIntegration_RenderSceneLightFunction) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    SceneRig rig;
    REQUIRE(rig.Begin());
    FakeResources::Entry& function = rig.resources.Ensure(LightFunctionAsset);
    FakeResources::Entry& broken = rig.resources.Ensure(BrokenLightFunctionAsset);
    broken.state = MaterialRenderState::Failed;

    const ObjectHandle plain = rig.AddLight<SpotLightComponent>();
    const ObjectHandle rect = rig.AddLight<RectLightComponent>();
    REQUIRE(!plain.IsNull() && !rect.IsNull());
    const auto setFunction = [&rig](ObjectHandle light, AssetId asset) noexcept {
        return IsTrue(
            rig.world->With<LightComponent>(light, [&rig, asset](LightComponent& value) noexcept {
                SoftObjectRef<Object> material(rig.allocator);
                return material.TryAssign(asset, {}).IsOk() &&
                       value.SetLightFunctionMaterial(material).IsOk();
            }));
    };
    REQUIRE(setFunction(rect, LightFunctionAsset));
    REQUIRE(
        IsTrue(rig.world->With<RectLightComponent>(rect, [](RectLightComponent& value) noexcept {
            return value.SetLightFunctionConeAngle(45.0f).IsOk() &&
                   value.SetLightFunctionScale(Vec3d(100.0, 200.0, 300.0)).IsOk() &&
                   value.SetLightFunctionFadeDistance(5000.0f).IsOk() &&
                   value.SetDisabledBrightness(0.25f).IsOk();
        })));

    // 올라오는 중: 광원 함수 광원만 미룬다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightDesc& spot = frame.packets[0].changes.lightAdds[0].desc;
    CHECK(spot.kind == render::RenderLightKind::Spot);
    CHECK(spot.lightFunctionMaterial.IsNull());
    CHECK(spot.lightFunctionScale == Vec3d(1024.0, 1024.0, 1024.0));
    CHECK(spot.lightFunctionFadeDistance == 100000.0f);
    CHECK(spot.lightFunctionDisabledBrightness == 0.5f);
    CHECK(spot.lightFunctionConeTan == 0.0f);
    CHECK(frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);

    // Ready: 렌더러 id·값을 싣는다.
    function.state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.lightAdds.Size() == 1);
    const render::RenderLightDesc& added = frame.packets[0].changes.lightAdds[0].desc;
    CHECK(!added.lightFunctionMaterial.IsNull());
    CHECK(added.lightFunctionScale == Vec3d(100.0, 200.0, 300.0));
    CHECK(added.lightFunctionFadeDistance == 5000.0f);
    CHECK(added.lightFunctionDisabledBrightness == 0.25f);
    CHECK(Near(static_cast<double>(added.lightFunctionConeTan), 1.0, 1e-6));
    CHECK(frame.packets[0].changes.pendingLoads == 0);
    rig.connection->Commit(true);

    // 바꾼 머티리얼이 올라오는 동안에는 보내지 않고 렌더러가 쥔 앞 것을 놓지 않는다.
    broken.state = MaterialRenderState::Loading;
    REQUIRE(setFunction(rect, BrokenLightFunctionAsset));
    for (int32 waiting = 0; waiting < 3; ++waiting) {
        REQUIRE(rig.Frame(frame));
        CHECK(frame.packets[0].changes.lightUpdates.IsEmpty() &&
              frame.packets[0].changes.materialRemoves.IsEmpty());
        CHECK(frame.packets[0].changes.pendingLoads == 1);
        rig.connection->Commit(true);
        REQUIRE(rig.Settle());
    }

    CHECK(rig.resources.Find(LightFunctionAsset)->releases == 0);

    // 실패한 머티리얼: Warning 한 번 뒤 광원 함수 없이 보낸다. 옛 머티리얼은 받아들여진 뒤 놓인다.
    broken.state = MaterialRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    REQUIRE(frame.packets[0].changes.lightUpdates.Size() == 1);
    CHECK(frame.packets[0].changes.lightUpdates[0].desc.lightFunctionMaterial.IsNull());
    CHECK(warnings.count == 1);
    rig.connection->Commit(true);
    // 사용자가 0이 된 머티리얼은 다음 packet이 렌더러 제거를 싣고, 그 표지 뒤에 놓인다.
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.materialRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    // 텍스처의 크기를 재지 않는 쓰임이라 두 종류로 하나씩 잡았다.
    CHECK(rig.resources.Find(LightFunctionAsset)->users == 0 &&
          rig.resources.Find(LightFunctionAsset)->unmeasuredUsers == 0 &&
          rig.resources.Find(LightFunctionAsset)->releases == 2);
    rig.connection->Commit(true);

    // 빼면 남은 머티리얼 사용자도 놓는다.
    REQUIRE(rig.world->DestroyComponent(rect));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.lightRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(BrokenLightFunctionAsset)->users == 0);
    rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 1);
}

// 지정 cube 반사 capture(Renderer 30.3절 RS7b5a): 텍스처가 올라오는 동안 추가를 미루고(적재 중으로
// 센다), Ready면 원천·handle·각도를 실어 추가하며, 빼면 제거가 받아들여진 뒤 텍스처를 놓는다.
TEST(WorldIntegration_RenderSceneReflectionCaptureCubemap) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle capture = rig.AddLight<SphereReflectionCaptureComponent>();
    REQUIRE(!capture.IsNull());
    REQUIRE(IsTrue(rig.world->With<SphereReflectionCaptureComponent>(
        capture, [&rig](SphereReflectionCaptureComponent& value) noexcept {
            SoftObjectRef<Object> cubemap(rig.allocator);
            return cubemap.TryAssign(CubeAsset, {}).IsOk() &&
                   value.SetSourceType(ReflectionSourceType::SpecifiedCubemap).IsOk() &&
                   value.SetSourceCubemapAngle(45.0f).IsOk() && value.SetCubemap(cubemap).IsOk();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureAdds.IsEmpty());
    CHECK(frame.packets[0].changes.pendingLoads == 1);
    rig.connection->Commit(true);

    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureAdds.Size() == 1);
    const render::RenderReflectionCaptureDesc& desc =
        frame.packets[0].changes.reflectionCaptureAdds[0].desc;
    CHECK(desc.source == render::RenderReflectionCaptureSource::SpecifiedCubemap);
    CHECK(desc.cubemap.slot == rig.resources.TextureSlot(CubeAsset) && desc.cubemapMips == 2);
    CHECK(Near(desc.sourceCubemapAngle, 45.0) && frame.packets[0].changes.pendingLoads == 0);
    rig.connection->Commit(true);
    CHECK(rig.resources.Find(CubeAsset)->users == 1 && rig.connection->LiveTextures() == 1);

    REQUIRE(rig.world->DestroyComponent(capture));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.reflectionCaptureRemoves.Size() == 1);
    // 제거가 받아들여지기 전에도, 받아들여진 직후(표지 도달 전)에도 놓지 않는다.
    CHECK(rig.resources.Find(CubeAsset)->releases == 0);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 1 && rig.resources.Find(CubeAsset)->users == 1);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(CubeAsset)->users == 0 &&
          rig.resources.Find(CubeAsset)->releases == 1);
    rig.connection->Commit(true);
}

// 쓸 수 없는 지정 cube 반사 capture(Renderer 53.12절): cube가 비었거나 cube가 아닌 텍스처면 Warning
// 한 번 뒤 null cube로 추가한다(렌더러가 기여 없이 센다). Ready cube로 바꾸면 갱신으로 싣는다.
TEST(WorldIntegration_RenderSceneReflectionCaptureUnusableCubemap) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    RenderSceneWarnings warnings;
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(warnings));
    LogInstallScope installed(logs);
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle capture = rig.AddLight<SphereReflectionCaptureComponent>();
    REQUIRE(!capture.IsNull());
    REQUIRE(IsTrue(rig.world->With<SphereReflectionCaptureComponent>(
        capture, [](SphereReflectionCaptureComponent& value) noexcept {
            return value.SetSourceType(ReflectionSourceType::SpecifiedCubemap).IsOk();
        })));
    const auto setCubemap = [&rig, capture](AssetId asset) noexcept {
        return IsTrue(rig.world->With<SphereReflectionCaptureComponent>(
            capture, [&rig, asset](SphereReflectionCaptureComponent& value) noexcept {
                SoftObjectRef<Object> cubemap(rig.allocator);
                return cubemap.TryAssign(asset, {}).IsOk() && value.SetCubemap(cubemap).IsOk();
            }));
    };
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    REQUIRE(frame.packets[0].changes.reflectionCaptureAdds.Size() == 1);
    CHECK(frame.packets[0].changes.reflectionCaptureAdds[0].desc.cubemap.IsNull());
    CHECK(frame.packets[0].changes.reflectionCaptureAdds[0].desc.cubemapMips == 0);
    CHECK(warnings.count == 1 && frame.packets[0].changes.pendingLoads == 0);
    rig.connection->Commit(true);

    FakeResources::Entry& flat = rig.resources.Ensure(FlatAsset);
    flat.textureState = TextureRenderState::Ready;
    flat.dimension = graphics::TextureDimension::Texture2D;
    REQUIRE(setCubemap(FlatAsset));
    REQUIRE(rig.Frame(frame));
    (void)logs.Pump();
    CHECK(warnings.count == 2);
    for (const render::RenderReflectionCaptureUpdate& update :
         frame.packets[0].changes.reflectionCaptureUpdates) {
        CHECK(update.desc.cubemap.IsNull());
    }

    rig.connection->Commit(true);

    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    REQUIRE(setCubemap(CubeAsset));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.reflectionCaptureUpdates.Size() == 1);
    const render::RenderReflectionCaptureDesc& ready =
        frame.packets[0].changes.reflectionCaptureUpdates[0].desc;
    CHECK(ready.cubemap.slot == rig.resources.TextureSlot(CubeAsset) && ready.cubemapMips == 2);
    rig.connection->Commit(true);
    (void)logs.Pump();
    CHECK(warnings.count == 2);
}

// Ready cube를 쥔 활성 sky light를 빼고 남은 sky light로 바꾸는 경로와, 놓기를 기다리는 cube를 다시
// 고르는 경로(Renderer 53.12절)다. 렌더러가 쥔 cube는 새 packet이 받아들여지고 표지가 도달해야
// 놓는다. 다시 고른 cube는 새 사용자로 다시 얻으므로 앞 사용자를 놓아도 남는다.
TEST(WorldIntegration_RenderSceneSkyLightCubemapSwitch) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const auto setCubemap = [&rig](ObjectHandle sky, AssetId asset) noexcept {
        return IsTrue(rig.world->With<SkyLightComponent>(
            sky, [&rig, asset](SkyLightComponent& value) noexcept {
                SoftObjectRef<Object> cubemap(rig.allocator);
                return value.SetSourceType(SkyLightSourceType::SpecifiedCubemap).IsOk() &&
                       cubemap.TryAssign(asset, {}).IsOk() && value.SetCubemap(cubemap).IsOk();
            }));
    };
    // 두 번째 cube다(이 시험에서는 mip이 있는 Ready cube로 쓴다).
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    rig.resources.Ensure(NoMipCubeAsset).textureState = TextureRenderState::Ready;
    const ObjectHandle first = rig.AddLight<SkyLightComponent>();
    REQUIRE(!first.IsNull() && setCubemap(first, NoMipCubeAsset));
    const ObjectHandle second = rig.AddLight<SkyLightComponent>();
    REQUIRE(!second.IsNull() && setCubemap(second, CubeAsset));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLight.cubemap.slot == rig.resources.TextureSlot(CubeAsset));
    rig.connection->Commit(true);

    // 활성 sky light를 빼면 남은 것의 cube로 바뀐다. 거부된 packet은 옛 cube를 놓지 않는다.
    REQUIRE(rig.world->DestroyComponent(second));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged &&
          frame.packets[0].changes.skyLight.cubemap.slot ==
              rig.resources.TextureSlot(NoMipCubeAsset));
    rig.connection->Commit(false);
    CHECK(rig.connection->PendingReleases() == 0 && rig.resources.Find(CubeAsset)->releases == 0);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);
    CHECK(rig.connection->PendingReleases() == 1 && rig.resources.Find(CubeAsset)->users == 1);

    // 앞 사용자가 놓기를 기다리는 동안 같은 cube를 다시 고른다.
    REQUIRE(setCubemap(first, CubeAsset));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLight.cubemap.slot == rig.resources.TextureSlot(CubeAsset));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Find(CubeAsset)->users == 1 &&
          rig.resources.Find(CubeAsset)->releases == 1);
    CHECK(rig.resources.Find(NoMipCubeAsset)->users == 0);
    CHECK(rig.connection->LiveTextures() == 1 && !frame.packets[0].changes.skyLightChanged);
    rig.connection->Commit(true);
}

// 지정 cube를 쥔 sky light가 있는 채로 연결을 떼면 모든 텍스처 사용자를 놓고(연결 소멸자가 가리지
// 않게 떼기 직후 확인), 장면 제거를 실은 packet 뒤 표지에서 Release한다(Renderer 30.3절 RS7b5a).
TEST(WorldIntegration_RenderSceneCubemapDetach) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle sky = rig.AddLight<SkyLightComponent>();
    REQUIRE(!sky.IsNull());
    rig.resources.Ensure(CubeAsset).textureState = TextureRenderState::Ready;
    REQUIRE(
        IsTrue(rig.world->With<SkyLightComponent>(sky, [&rig](SkyLightComponent& value) noexcept {
            SoftObjectRef<Object> cubemap(rig.allocator);
            return cubemap.TryAssign(CubeAsset, {}).IsOk() &&
                   value.SetSourceType(SkyLightSourceType::SpecifiedCubemap).IsOk() &&
                   value.SetCubemap(cubemap).IsOk();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.skyLight.cubemap.slot == rig.resources.TextureSlot(CubeAsset));
    rig.connection->Commit(true);
    CHECK(rig.connection->LiveTextures() == 1);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.connection->LiveTextures() == 0 && rig.connection->PendingReleases() == 1);
    CHECK(rig.resources.Find(CubeAsset)->releases == 0);
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
    rig.connection->Update();
    CHECK(rig.resources.Find(CubeAsset)->users == 0 &&
          rig.resources.Find(CubeAsset)->releases == 1);
}

} // namespace render_scene_tests_file
