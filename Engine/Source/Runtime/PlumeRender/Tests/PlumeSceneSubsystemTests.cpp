#include "PlumeSceneRig.h"

#include "../Private/PlumeRegistryAssetLookup.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/InitializerList.h>
#include <Core/Math/Shapes.h>
#include <Plume/PlumeMeshRenderInfo.h>
#include <Plume/PlumeMeshRenderInfoLookup.h>
#include <TestSupport/Test.h>

// Plume 장면 표현 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절·
// 10.18.9절 PU6c2): bridge·입자 공급자 걸기, 효과 컴포넌트 Render 상태와 입자 행의 수명(숨김·숨은
// caster·연결 나중), 변환, tick 뒤 행 경계, tick한 효과만 보기.
namespace plume_scene_subsystem_tests_file {

using namespace rocks;
using namespace rocks::plume_render_test;

namespace {

constexpr double WideExtent = 50.0;

// packet 안 id의 경계 갱신 수다.
usize BoundsUpdatesOf(const render::SceneChangeList& changes,
                      render::RenderInstanceId instance) noexcept {
    usize count = 0;
    for (const auto& update : changes.boundsUpdates) {
        if (update.id == instance) {
            ++count;
        }
    }

    return count;
}

} // namespace

// 장면 표현은 PlumeWorldSubsystem과 RenderSceneSubsystem이 모두 있을 때만 bridge·입자 공급자로
// 자기를 건다. 걸지 않았으면 AddEffect는 WrongContext다.
TEST(PlumeRender_SceneHooks) {
    {
        PlumeSceneRig rig;
        REQUIRE(rig.Begin());
        REQUIRE((rig.plume != nullptr && rig.scene != nullptr));
        CHECK(rig.plumeScene->IsHooked());
        CHECK(rig.plume->SceneBridge() == rig.plumeScene);
        CHECK(rig.scene->ParticleSource() == rig.plumeScene);
        CHECK(rig.plumeScene->DefaultPixelCoverage());
        CHECK(rig.plumeScene->EffectCount() == 0);
    }

    {
        PlumeSceneRig rig(PlumeSceneWorld::WithoutPlume);
        REQUIRE(rig.Begin());
        CHECK(rig.plume == nullptr);
        CHECK(!rig.plumeScene->IsHooked());
        CHECK(rig.scene->ParticleSource() == nullptr);
        const ObjectHandle component = rig.Spawn();
        REQUIRE(!component.IsNull());
        // subsystem이 없어 bridge도 없다(전용 서버와 같다 — PUD159).
        REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
            CHECK(!effect.HasSystemState(SystemStateKind::Render));
        }));
        CHECK(rig.plumeScene->AddEffect(component).Error() == ErrorCode::WrongContext);
        CHECK(rig.plumeScene->EffectCount() == 0);
    }

    {
        PlumeSceneRig rig(PlumeSceneWorld::WithoutRenderScene);
        REQUIRE(rig.Begin());
        CHECK(rig.scene == nullptr);
        CHECK(!rig.plumeScene->IsHooked());
        CHECK(rig.plume->SceneBridge() == nullptr);
    }
}

// Render 상태를 가진 효과 컴포넌트마다 입자 행이 하나다: 추가는 Particles 인스턴스로 실리고(경계는
// 컴포넌트 SceneBounds, wireframe 빨강), 이동은 변환 갱신, 파괴는 제거다.
TEST(PlumeRender_SceneEffectRow) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    ObjectHandle actor;
    const ObjectHandle component = rig.Spawn(&actor);
    REQUIRE(!component.IsNull());
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.HasSystemState(SystemStateKind::Render));
    }));
    CHECK(rig.plumeScene->EffectCount() == 1);
    const RenderPrimitiveId primitive = rig.PrimitiveOf(component);
    REQUIRE(!primitive.IsNull());
    // 같은 컴포넌트를 다시 넣을 수 없다.
    CHECK(rig.plumeScene->AddEffect(component).Error() == ErrorCode::AlreadyExists);

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& added = frame.packets[0].changes;
    REQUIRE(added.adds.Size() == 1);
    const render::RenderInstanceDesc& desc = added.adds[0].desc;
    CHECK(desc.kind == render::RenderInstanceKind::Particles);
    CHECK(desc.wireframeColor == Color(255, 0, 0, 255));
    CHECK(desc.localBounds.center == Vec3d::Zero());
    CHECK(desc.localBounds.extent == Vec3d(1.0, 1.0, 1.0));
    CHECK(desc.localBounds.sphereRadius == 1.0);
    const render::RenderInstanceId instance = added.adds[0].id;
    CHECK(rig.scene->ParticleInstanceOf(primitive) == instance);
    REQUIRE(rig.Accept());

    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0)));
    }));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
    CHECK(frame.packets[0].changes.transforms[0].id == instance);
    REQUIRE(rig.Accept());

    REQUIRE(rig.world->DestroyActor(actor));
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.removes.Size() == 1);
    CHECK(frame.packets[0].changes.removes[0] == instance);
    CHECK(rig.plumeScene->EffectCount() == 0);
    CHECK(rig.plumeScene->FindEffect(component) == nullptr);
}

// 숨은 효과는 표현만 있고 행이 없다(Render 상태는 그대로라 설정이 바뀌면 다시 정한다 — 메시와
// 같다). 숨어도 그림자를 그리는 caster(castHiddenShadow)와 숨어도 간접 조명에 기여하는 효과는 행을
// 가진다(렌더 장면 공용 판정 — WantsRenderScenePrimitive). 숨김을 풀면 행이 돌아온다.
TEST(PlumeRender_SceneHiddenEffect) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    CHECK(!rig.PrimitiveOf(component).IsNull());
    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { effect.SetHiddenInGame(true); }));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.plumeScene->EffectCount() == 1);
    CHECK(rig.PrimitiveOf(component).IsNull());
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.HasSystemState(SystemStateKind::Render));
        effect.SetCastShadow(true);
        effect.SetCastHiddenShadow(true);
    }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(!rig.PrimitiveOf(component).IsNull());
    REQUIRE(rig.On(component,
                   [](EffectComponent& effect) noexcept { effect.SetCastHiddenShadow(false); }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.PrimitiveOf(component).IsNull());

    // 숨어도 동적 간접 조명에 기여하면 행을 가진다.
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        effect.SetAffectDynamicIndirectLighting(true);
        effect.SetAffectIndirectLightingWhileHidden(true);
    }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(!rig.PrimitiveOf(component).IsNull());
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        effect.SetAffectIndirectLightingWhileHidden(false);
    }));
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(rig.PrimitiveOf(component).IsNull());

    // 숨김을 풀면 다시 행을 가진다.
    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { effect.SetHiddenInGame(false); }));
    REQUIRE(rig.Frame(frame));
    CHECK(!rig.PrimitiveOf(component).IsNull());
    CHECK(ParticleAdds(frame.packets[0].changes) == 1);
    REQUIRE(rig.Accept());
}

// 렌더 연결이 World보다 늦게 붙으면 장면이 Render 상태를 다시 만들어 그때 행이 생긴다.
TEST(PlumeRender_SceneConnectionLater) {
    PlumeSceneRig rig;
    REQUIRE(rig.Begin(false));
    CHECK(rig.plumeScene->IsHooked());
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    // 연결 전에는 표현만 있고 행이 없다.
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.HasSystemState(SystemStateKind::Render));
    }));
    CHECK(rig.plumeScene->EffectCount() == 1);
    CHECK(rig.PrimitiveOf(component).IsNull());

    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(rig.plumeScene->EffectCount() == 1);
    CHECK(!rig.PrimitiveOf(component).IsNull());
    REQUIRE(frame.packets.Size() == 1);
    CHECK(ParticleAdds(frame.packets[0].changes) == 1);
}

// tick 뒤 장면 표현이 경계 규칙으로 행 경계를 보낸다: 첫 tick은 추가 값을 바꾸고(지금 경계가 없음),
// 커진 경계는 다음 packet의 경계 갱신이다. 표현은 본 인스턴스 tick 표지를 기억한다.
TEST(PlumeRender_SceneBoundsAfterTick) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    CHECK(proxy->seenTickSerial == instance->TickSerial());
    CHECK(instance->TickSerial() > (uint64{1} << 32));
    ComponentBounds sent;
    REQUIRE(rig.On(component, [&sent](EffectComponent& effect) noexcept {
        CHECK(effect.CurrentSceneBounds().valid);
        sent = effect.SceneBounds();
    }));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(SameRowBounds(frame.packets[0].changes.adds[0].desc.localBounds, sent));
    const render::RenderInstanceId row = frame.packets[0].changes.adds[0].id;
    REQUIRE(rig.Accept());

    // 경계를 넓히면 다음 tick 뒤 경계 갱신이 실린다(고정 경계는 다음 인스턴스 tick부터 보인다).
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetSystemFixedBounds(Box<double>{Vec3d(-WideExtent, -WideExtent, -WideExtent),
                                                      Vec3d(WideExtent, WideExtent, WideExtent)}));
    }));
    bool updated = false;
    for (int32 attempt = 0; attempt < 2 && !updated; ++attempt) {
        REQUIRE(rig.Frame(frame));
        updated = BoundsUpdatesOf(frame.packets[0].changes, row) == 1;
        REQUIRE(rig.Accept());
    }

    REQUIRE(updated);
    REQUIRE(rig.On(component, [&sent](EffectComponent& effect) noexcept {
        CHECK(effect.CurrentSceneBounds().max == Vec3d(WideExtent, WideExtent, WideExtent));
        sent = effect.SceneBounds();
    }));
    const auto& updates = frame.packets[0].changes.boundsUpdates;
    for (const auto& update : updates) {
        if (update.id == row) {
            CHECK(SameRowBounds(update.localBounds, sent));
        }
    }
}

// tick한 효과만 경계를 본다: 강제 갱신 시간이 0이라 볼 때마다 바뀌는 두 효과 중 멈춘
// 효과(TickCount가 그대로)는 경계 갱신을 보내지 않는다.
TEST(PlumeRender_SceneTickedOnly) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    const ObjectHandle running = rig.Spawn();
    const ObjectHandle paused = rig.Spawn();
    REQUIRE((!running.IsNull() && !paused.IsNull()));
    for (const ObjectHandle component : {running, paused}) {
        REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
            effect.maxTimeBeforeForceUpdateTransform = 0.0f;
        }));
        REQUIRE(rig.Load(component));
    }

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 2);
    const render::RenderInstanceId runningRow =
        rig.scene->ParticleInstanceOf(rig.PrimitiveOf(running));
    const render::RenderInstanceId pausedRow =
        rig.scene->ParticleInstanceOf(rig.PrimitiveOf(paused));
    REQUIRE((!runningRow.slot.IsNull() && !pausedRow.slot.IsNull()));
    REQUIRE(rig.Accept());
    REQUIRE(
        rig.On(paused, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); }));
    const int32 pausedTicks = rig.InstanceOf(paused)->TickCount();

    REQUIRE(rig.Frame(frame));
    CHECK(rig.InstanceOf(paused)->TickCount() == pausedTicks);
    CHECK(BoundsUpdatesOf(frame.packets[0].changes, runningRow) == 1);
    CHECK(BoundsUpdatesOf(frame.packets[0].changes, pausedRow) == 0);
    REQUIRE(rig.Accept());
}

// reset은 TickCount를 0으로 되돌리지만 tick 표지는 되돌리지 않는다: 알림 사이에 reset과 tick이
// 함께 일어나 TickCount가 지난번 본 값과 같아져도 tick한 효과로 보고, reset이 지운 경계를 다시
// 채운다(리뷰 지적 — TickCount를 키로 쓰면 영원히 건너뜀).
TEST(PlumeRender_SceneResetBetweenNotices) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->TickCount() == 1);
    const uint64 serialBefore = instance->TickSerial();

    // 알림 없이 reset한다(다음 프레임 tick 뒤 TickCount는 다시 1).
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        effect.Activate(true);
        CHECK(!effect.CurrentSceneBounds().valid);
    }));
    REQUIRE(rig.InstanceOf(component) == instance);
    CHECK(instance->TickSerial() == serialBefore);
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    CHECK(instance->TickCount() == 1);
    CHECK(instance->TickSerial() > serialBefore);
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.CurrentSceneBounds().valid);
    }));
}

// solo tick·전진은 그 효과만 본다(OnEffectTicked): 전진한 효과는 경계를 고치고 다른 효과의 표지는
// 그대로다. 모르는 handle은 무동작이다.
TEST(PlumeRender_SceneEffectTicked) {
    PlumeSceneRig rig;
    REQUIRE((rig.Begin() && rig.Prime()));
    const ObjectHandle advanced = rig.Spawn();
    const ObjectHandle other = rig.Spawn();
    REQUIRE((!advanced.IsNull() && !other.IsNull()));
    REQUIRE((rig.Load(advanced) && rig.Load(other)));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    const uint64 otherSeen = rig.plumeScene->FindEffect(other)->seenTickSerial;
    REQUIRE(rig.On(advanced, [](EffectComponent& effect) noexcept {
        effect.Activate(true);
        CHECK(!effect.CurrentSceneBounds().valid);
        CHECK(effect.AdvanceSimulation(1, static_cast<float>(PlumeSceneFrameSeconds)));
        CHECK(effect.CurrentSceneBounds().valid);
    }));
    CHECK(rig.plumeScene->FindEffect(advanced)->seenTickSerial ==
          rig.InstanceOf(advanced)->TickSerial());
    CHECK(rig.plumeScene->FindEffect(other)->seenTickSerial == otherSeen);
    rig.plumeScene->OnEffectTicked(ObjectHandle{});
    CHECK(rig.plumeScene->EffectCount() == 2);
}

// 기본 에셋 찾기: 에셋 매니저가 없는 World(장면 rig — ComponentAssetLoader 없음)에서는 모든 객체가
// null id이고 메시 lease는 빈 lease로 성공한다(렌더 캐시가 에셋 id로 스스로 요청 — 10.21.5절).
TEST(PlumeRender_RegistryAssetLookupWithoutManager) {
    PlumeSceneRig rig;
    REQUIRE(rig.Begin());
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    PlumeRegistryAssetLookup lookup(*rig.world);
    CHECK(lookup.MeshAsset(component).IsNull());
    CHECK(lookup.MeshAsset(ObjectHandle{}).IsNull());
    CHECK(lookup.MaterialAsset(component).IsNull());
    CHECK(lookup.TextureAsset(component).IsNull());
    auto lease = lookup.AcquireMeshLease(AssetId{Guid{0x504c4d4553480000ull, 1}});
    REQUIRE(lease);
    CHECK(!lease.Value().IsValid());
    // 메시 정보 찾기도 매니저가 없으면 모든 메시가 NotFound다.
    PlumeMeshRenderInfo info(TestAllocator());
    info.lodCount = 3;
    auto found = lookup.MeshInfo().Find(component, info);
    REQUIRE(found);
    CHECK(found.Value() == PlumeMeshRenderInfoStatus::NotFound);
    CHECK(info.lodCount == 0);
    CHECK(!lookup.MeshInfo().IsLiveMesh(component));
    CHECK(!lookup.MeshInfo().IsMaterial(component));
}

} // namespace plume_scene_subsystem_tests_file
