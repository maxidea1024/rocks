#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <EnginePlume/EffectComponent.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeBasicParticleData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.generated.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.h>
#include <World/World.h>

// PU8f4 Export 포트 World 시험이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.5·9.15.11절, World 객체 값 9.15.4절 개정 166). 쿠킹한 시스템(User.EX Export 포트 — handler
// 매개변수 User.H, 입자 갱신이 상수 값을 모음)을 효과 컴포넌트로 돌리고, World handler 객체를
// SetWorldObject로 넣어 phase 항목 끝 전달을 본다.
namespace rocks::plume_effect_export_test {

using namespace rocks::plume_system_cook_load_test;

namespace {

constexpr StringView HandlerName = "H";
constexpr StringView ExportName = "EX";
constexpr StringView MissingName = "Missing";
// LoadObjectLow 시스템의 객체 User 선언 둘(object·staticMesh)이다.
constexpr StringView ThingName = "Thing";
constexpr StringView MeshName = "Mesh";
constexpr int32 SteadyFrames = 3;
constexpr StringView AssetHandlerWarning =
    "Plume export port {System}: {Name} holds an asset object; the callback handler must be a "
    "World object";
constexpr StringView GoneWarning =
    "Plume export port: the callback handler is gone; {Count} particles dropped";
constexpr StringView NotHandlerWarning =
    "Plume export port: {Class} does not implement IPlumeParticleCallbackHandler; particle data "
    "dropped";
constexpr StringView NotSetWarning = "Effect parameter {Name} World object was not set ({Error})";
constexpr StringView NotAppliedWarning =
    "Effect parameter {Name} World object was not applied ({Error})";
constexpr StringView DroppedInfo = "Plume dropped {Count} deferred port calls at world cleanup";
// 시험이 꾸민 다른 Registry handle의 slot·generation이다(검사는 registry 칸에서 끝난다).
constexpr uint32 ForeignSlot = 1;
constexpr uint32 ForeignGeneration = 1;

AssetId ExportSystem() noexcept {
    return SystemCookId(LoadExportLow);
}

AssetId WarmupSystem() noexcept {
    return SystemCookId(LoadExportWarmupLow);
}

// 시스템 준비·활성까지 돌린다(로드 통지 → 활성 → 한 프레임).
void Settle(CookLoadRig& rig) noexcept {
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
}

void Frames(CookLoadRig& rig, int32 count) noexcept {
    for (int32 frame = 0; frame < count; ++frame) {
        REQUIRE(rig.Tick());
    }
}

RootRef<PlumeFixtureExportHandler> NewHandler(CookLoadRig& rig) noexcept {
    ObjectRegistry& objects = rig.world->Objects();
    auto made = objects.NewObject<PlumeFixtureExportHandler>(rig.world->Access(),
                                                             TypeIdOf<PlumeFixtureExportHandler>());
    Need(static_cast<bool>(made), "export handler object failed");
    return Move(made.Value());
}

void Discard(CookLoadRig& rig, ObjectHandle handle) noexcept {
    CHECK(static_cast<bool>(rig.world->Objects().Discard(rig.world->Access(), handle)));
}

// handler가 받은 기록의 사본이다(Borrow를 단언 동안 쥐지 않는다).
struct Received {
    int32 calls = 0;
    usize total = 0;
    PlumeBasicParticleData first{};
    AssetId lastSystem;
    Vec3d lastOffset = Vec3d::Zero();
};

Received Read(CookLoadRig& rig, ObjectHandle handle) noexcept {
    ObjectRegistry& objects = rig.world->Objects();
    auto writable = objects.ResolveForWrite<PlumeFixtureExportHandler>(rig.world->Access(), handle);
    Need(static_cast<bool>(writable), "export handler read failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "export handler pointer failed");
    const PlumeFixtureExportHandler& handler = *pointer.Value();
    Received received;
    received.calls = handler.calls;
    received.total = handler.total;
    received.first = handler.first[0];
    received.lastSystem = handler.lastSystem;
    received.lastOffset = handler.lastOffset;
    return received;
}

bool SameParticle(const PlumeBasicParticleData& particle) noexcept {
    return particle.position == Vec3d(SystemCookExportPosition[0], SystemCookExportPosition[1],
                                      SystemCookExportPosition[2]) &&
           particle.size == SystemCookExportSize &&
           particle.velocity == Vec3d(SystemCookExportVelocity[0], SystemCookExportVelocity[1],
                                      SystemCookExportVelocity[2]);
}

// handler hook 상태다(첫 호출에서만 효과 API를 부른다).
struct HookState {
    CookLoadRig* rig = nullptr;
    // 첫 호출에서 바로 끝낼 효과·한 step 전진할 효과·다시 활성(warmup)할 효과다(빈 handle이면 하지
    // 않는다).
    ObjectHandle removeEffect;
    ObjectHandle advanceEffect;
    ObjectHandle activateEffect;
    int32 fired = 0;
    // 첫 호출에서 World 정리(OnWorldEndPlay)를 부른다.
    bool cleanup = false;
    // handler 안 DeliverDeferredCalls 결과(전달 중 — 무동작 성공)다.
    bool nestedDelivered = false;
};

void ExportHook(PlumeFixtureExportHandler&, void* context) noexcept {
    HookState& state = *static_cast<HookState*>(context);
    if (state.fired++ != 0) {
        return;
    }

    if (!state.removeEffect.IsNull()) {
        state.rig->On(state.removeEffect,
                      [](EffectComponent& effect) noexcept { effect.DeactivateImmediate(); });
    }

    if (!state.advanceEffect.IsNull()) {
        state.rig->On(state.advanceEffect, [](EffectComponent& effect) noexcept {
            CHECK(effect.AdvanceSimulation(1, static_cast<float>(LoadFrameSeconds)).IsOk());
        });
    }

    if (!state.activateEffect.IsNull()) {
        state.rig->On(state.activateEffect,
                      [](EffectComponent& effect) noexcept { effect.Activate(true); });
    }

    PlumeWorldSubsystem* subsystem = state.rig->world->GetSubsystem<PlumeWorldSubsystem>();
    state.nestedDelivered = subsystem != nullptr && subsystem->DeliverDeferredCalls().IsOk();
    if (state.cleanup && subsystem != nullptr) {
        subsystem->OnWorldEndPlay(*state.rig->world);
    }
}

void SetHook(CookLoadRig& rig, ObjectHandle handle, HookState* state) noexcept {
    ObjectRegistry& objects = rig.world->Objects();
    auto writable = objects.ResolveForWrite<PlumeFixtureExportHandler>(rig.world->Access(), handle);
    Need(static_cast<bool>(writable), "export handler write failed");
    auto pointer = writable.Value().Get();
    Need(static_cast<bool>(pointer), "export handler pointer failed");
    pointer.Value()->hook = state != nullptr ? &ExportHook : nullptr;
    pointer.Value()->hookContext = state;
}

ObjectHandle SpawnExport(CookLoadRig& rig, ObjectHandle handler, bool solo = false,
                         AssetId system = ExportSystem()) noexcept {
    return rig.SpawnWith(system, StringView(), [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetWorldObject(HandlerName, handler).IsOk());
        CHECK(effect.SetForceSolo(solo).IsOk());
    });
}

// 다른 시스템 자산 참조다(object 선언은 아무 에셋이나 받는다 — 에셋 값 시험).
SoftObjectRef<Object> AssetReference(CookLoadRig& rig) noexcept {
    SoftObjectRef<Object> reference(rig.allocator);
    Need(reference.TryAssign(SystemCookId(SystemCookSystemLow), StringView()).IsOk(),
         "asset reference failed");
    return reference;
}

} // namespace

// 등록 전 SetWorldObject가 첫 활성에 들어가고, phase 항목 끝에 handler가 모은 값을 받는다(시스템
// 자산·offset 0·상수 값). GetObject는 에셋 공간(기본 객체 없음 — 빈 handle)이고 GetWorldObject는
// World 값이다.
TEST(PlumeExport_WorldDelivery) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle component =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    const Received first = Read(rig, handler.Handle());
    CHECK(first.calls > 0);
    CHECK(first.total > 0);
    CHECK(SameParticle(first.first));
    CHECK(first.lastSystem == ExportSystem());
    CHECK(first.lastOffset == Vec3d::Zero());
    // 프레임마다 한 번씩 이어 받는다.
    Frames(rig, SteadyFrames);
    const Received later = Read(rig, handler.Handle());
    CHECK(later.calls == first.calls + SteadyFrames);
    CHECK(later.total > first.total);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.GetWorldObject(HandlerName).Value() == handler.Handle());
        CHECK(effect.GetObject(HandlerName).Value().IsNull());
        const PlumeSystemInstance* instance = effect.Instance();
        REQUIRE(instance != nullptr);
        CHECK(instance->Users().GetObjectSpace(SystemCookExportHandlerName).Value() ==
              PlumeObjectSpace::World);
    });
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 0);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// handler 없음(기본 객체 없는 object 매개변수)은 모으지 않고 경고도 없다. 실행 중 SetWorldObject는
// 다음 tick부터 들어가고, ClearWorldObject는 다시 handler 없음이다.
TEST(PlumeExport_WorldHandlerChange) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> firstHandler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> secondHandler = NewHandler(rig);
    const ObjectHandle component = rig.Spawn(ExportSystem());
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    Frames(rig, SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 0);
    CHECK(logs.Count(LogLevel::Warning, GoneWarning) == 0);
    CHECK(Read(rig, firstHandler.Handle()).calls == 0);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, firstHandler.Handle()).IsOk());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, firstHandler.Handle()).calls == 1);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, secondHandler.Handle()).IsOk());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, firstHandler.Handle()).calls == 1);
    CHECK(Read(rig, secondHandler.Handle()).calls == 1);
    // 빈 handle World 값은 "객체 없음"이다(모으지 않음, 경고 없음).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, ObjectHandle{}).IsOk());
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, secondHandler.Handle()).calls == 1);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, secondHandler.Handle()).IsOk());
        REQUIRE(effect.ClearWorldObject(HandlerName).IsOk());
        // 없는 이름의 Clear는 아무것도 하지 않는다.
        CHECK(effect.ClearWorldObject(HandlerName).IsOk());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, secondHandler.Handle()).calls == 1);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 0);
    Discard(rig, firstHandler.Handle());
    firstHandler.Reset();
    Discard(rig, secondHandler.Handle());
    secondHandler.Reset();
}

// 에셋 값(SetObject)이 handler 자리에 있으면 같은 값 동안 경고 한 번 뒤 모으지 않는다. World 값이
// 가리면 모으고, GetObject는 가려진 에셋 값이다. ClearWorldObject 뒤 같은 에셋이면 다시 한 번
// 경고한다. 같은 이름 SetObject는 World 값을 지운다.
TEST(PlumeExport_WorldAssetValue) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle component =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetObject(HandlerName, AssetReference(rig)).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    Frames(rig, SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 1);
    ObjectHandle asset;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        asset = effect.GetObject(HandlerName).Value();
    });
    REQUIRE(!asset.IsNull());

    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        CHECK(effect.GetObject(HandlerName).Value() == asset);
        CHECK(effect.GetWorldObject(HandlerName).Value() == handler.Handle());
    });
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == SteadyFrames);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.ClearWorldObject(HandlerName).IsOk());
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
    });
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 2);

    // 같은 이름 SetObject가 World 값을 지운다(마지막 호출이 이긴다).
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls == SteadyFrames + 1);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetObject(HandlerName, AssetReference(rig)).IsOk());
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
        CHECK(effect.GetObject(HandlerName).Value() == asset);
    });
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == SteadyFrames + 1);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 3);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// 대기 중 에셋 override를 World 값이 가리면 준비 통지 뒤에도 World 값이 남고(slot 맞추기가 덮지
// 않음), 다시 활성 뒤에도 남는다(ApplyOverrides가 마지막에 넣음).
TEST(PlumeExport_WorldKeepsOverAssetLoads) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle component =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetObject(HandlerName, AssetReference(rig)).IsOk());
            CHECK(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.ObjectLoadState(0) == EffectObjectLoad::Ready);
    });
    Frames(rig, SteadyFrames);
    const int32 before = Read(rig, handler.Handle()).calls;
    CHECK(before > 0);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 0);
    rig.On(component, [&](EffectComponent& effect) noexcept { effect.Activate(true); });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls > before);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        const PlumeSystemInstance* instance = effect.Instance();
        REQUIRE(instance != nullptr);
        CHECK(instance->Users().GetObject(SystemCookExportHandlerName).Value() == handler.Handle());
        CHECK(instance->Users().GetObjectSpace(SystemCookExportHandlerName).Value() ==
              PlumeObjectSpace::World);
    });
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == 0);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// SetWorldObject 오류(값 그대로, Warning): 없는 이름 NotFound, DataPort 선언 TypeMismatch, 다른
// Registry handle InvalidArgument(준비 전에도), 지워진 handle StaleHandle. 준비 전에 남긴 없는
// 이름은 활성 때 Warning 뒤 빠진다. SetSystem(resetOverrides=false)는 World 값을 남기고(새 시스템에
// 없는 이름은 활성 때 Warning), resetOverrides=true는 비운다.
TEST(PlumeExport_WorldObjectErrors) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> gone = NewHandler(rig);
    const ObjectHandle goneHandle = gone.Handle();
    Discard(rig, goneHandle);
    gone.Reset();
    const ObjectHandle foreign{rig.manager->Registry().HandleDomain(), ForeignSlot,
                               ForeignGeneration};
    const ObjectHandle component =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetWorldObject(HandlerName, foreign).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(effect.SetWorldObject(HandlerName, goneHandle).Error() == ErrorCode::StaleHandle);
            // 준비 전 이름·타입은 보지 않는다.
            CHECK(effect.SetWorldObject(MissingName, handler.Handle()).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(logs.Count(LogLevel::Warning, NotSetWarning) == 2);
    CHECK(logs.Count(LogLevel::Warning, NotAppliedWarning) >= 1);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetWorldObject(MissingName, handler.Handle()).Error() == ErrorCode::NotFound);
        CHECK(effect.SetWorldObject(ExportName, handler.Handle()).Error() ==
              ErrorCode::TypeMismatch);
        CHECK(effect.GetWorldObject(MissingName).Error() == ErrorCode::NotFound);
        CHECK(effect.GetWorldObject(ExportName).Error() == ErrorCode::TypeMismatch);
        REQUIRE(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        CHECK(effect.SetWorldObject(HandlerName, goneHandle).Error() == ErrorCode::StaleHandle);
        CHECK(effect.GetWorldObject(HandlerName).Value() == handler.Handle());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls == 1);

    auto change = [&](AssetId system, bool resetOverrides) noexcept {
        rig.On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> next(rig.allocator);
            REQUIRE(next.TryAssign(system, StringView()).IsOk());
            REQUIRE(effect.SetSystem(next, resetOverrides).IsOk());
        });
        Settle(rig);
        REQUIRE(rig.IsActive(component));
    };
    const uint32 appliedBefore = logs.Count(LogLevel::Warning, NotAppliedWarning);
    change(SystemCookId(SystemCookSystemLow), false);
    CHECK(logs.Count(LogLevel::Warning, NotAppliedWarning) > appliedBefore);
    change(ExportSystem(), false);
    const int32 kept = Read(rig, handler.Handle()).calls;
    CHECK(kept > 1);
    change(SystemCookId(SystemCookSystemLow), true);
    change(ExportSystem(), false);
    rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
    });
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == kept);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// SetWorldObject 할당 실패는 OutOfMemory이고(Warning 한 줄) 목록을 그대로 둔다: 새 이름은 값이 없고
// 모으지 않으며, 할당이 돌아오면 같은 호출이 성공한다(9.15.11절).
TEST(PlumeExport_WorldObjectOutOfMemory) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle component = rig.Spawn(ExportSystem());
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    rig.On(component, [&](EffectComponent& effect) noexcept {
        rig.allocator.failing = true;
        const ErrorCode failed = effect.SetWorldObject(HandlerName, handler.Handle()).Error();
        rig.allocator.failing = false;
        CHECK(failed == ErrorCode::OutOfMemory);
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
    });
    CHECK(logs.Count(LogLevel::Warning, NotSetWarning) == 1);
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == 0);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        CHECK(effect.GetWorldObject(HandlerName).Value() == handler.Handle());
    });
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls == 1);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// 지워진 handler를 가리킨 채 효과가 돌면 handler마다 경고 한 번이다. interface 없는 World 객체(효과
// 컴포넌트 자신)도 handler마다 경고 한 번이다.
TEST(PlumeExport_WorldBadHandlers) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle component =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetWorldObject(HandlerName, handler.Handle()).IsOk());
        });
    Settle(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(Read(rig, handler.Handle()).calls > 0);
    Discard(rig, handler.Handle());
    handler.Reset();
    Frames(rig, SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, GoneWarning) == 1);

    rig.On(component, [&](EffectComponent& effect) noexcept {
        REQUIRE(effect.SetWorldObject(HandlerName, component).IsOk());
    });
    Frames(rig, SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, NotHandlerWarning) == 1);
}

// solo 효과는 보조 tick 끝(TickSoloEffect)에서, 전진(AdvanceSimulation)은 그 호출 끝에서 보낸다
// (전진 step마다 호출 하나 — tick을 기다리지 않는다).
TEST(PlumeExport_WorldSoloAndAdvance) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    RootRef<PlumeFixtureExportHandler> soloHandler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> advanceHandler = NewHandler(rig);
    const ObjectHandle solo = SpawnExport(rig, soloHandler.Handle(), true);
    const ObjectHandle advanced = SpawnExport(rig, advanceHandler.Handle());
    Settle(rig);
    REQUIRE((rig.IsActive(solo) && rig.IsActive(advanced)));
    rig.On(solo, [&](EffectComponent& effect) noexcept { CHECK(effect.RequiresSolo()); });
    const int32 soloBefore = Read(rig, soloHandler.Handle()).calls;
    CHECK(soloBefore > 0);
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, soloHandler.Handle()).calls == soloBefore + SteadyFrames);

    constexpr int32 AdvanceTicks = 3;
    const int32 advanceBefore = Read(rig, advanceHandler.Handle()).calls;
    rig.On(advanced, [&](EffectComponent& effect) noexcept {
        REQUIRE(
            effect.AdvanceSimulation(AdvanceTicks, static_cast<float>(LoadFrameSeconds)).IsOk());
    });
    CHECK(Read(rig, advanceHandler.Handle()).calls == advanceBefore + AdvanceTicks);
    Discard(rig, soloHandler.Handle());
    soloHandler.Reset();
    Discard(rig, advanceHandler.Handle());
    advanceHandler.Reset();
}

// handler 안에서 효과 API를 부른다: 같은 handler를 쓰는 다른 효과를 바로 끝내도 이미 넣은 그 효과의
// 호출은 잡은 값으로 간다(인스턴스를 가리키지 않음). handler 안 전진은 새 호출을 바깥 비우기 뒤에
// 잇고, handler 안 DeliverDeferredCalls는 무동작 성공이다(재진입 없음).
TEST(PlumeExport_WorldHandlerCallsEffects) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> otherHandler = NewHandler(rig);
    const ObjectHandle first = SpawnExport(rig, handler.Handle());
    const ObjectHandle second = SpawnExport(rig, handler.Handle());
    const ObjectHandle third = SpawnExport(rig, otherHandler.Handle());
    Settle(rig);
    REQUIRE((rig.IsActive(first) && rig.IsActive(second) && rig.IsActive(third)));
    // 효과 둘이 프레임마다 하나씩 보낸다.
    const int32 steady = Read(rig, handler.Handle()).calls;
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls == steady + 2);

    HookState state;
    state.rig = &rig;
    state.removeEffect = second;
    state.advanceEffect = third;
    SetHook(rig, handler.Handle(), &state);
    const int32 before = Read(rig, handler.Handle()).calls;
    const int32 otherBefore = Read(rig, otherHandler.Handle()).calls;
    REQUIRE(rig.Tick());
    // 첫 호출이 second를 끝내도 이번 프레임 호출 둘은 모두 간다.
    CHECK(Read(rig, handler.Handle()).calls == before + 2);
    CHECK(!rig.IsActive(second));
    // third는 이번 프레임 호출 + handler 안 전진의 호출 하나(같은 비우기에서 이어 감)다.
    CHECK(Read(rig, otherHandler.Handle()).calls == otherBefore + 2);
    CHECK(state.nestedDelivered);
    SetHook(rig, handler.Handle(), nullptr);
    REQUIRE(rig.Tick());
    CHECK(Read(rig, handler.Handle()).calls == before + 3);
    Discard(rig, handler.Handle());
    handler.Reset();
    Discard(rig, otherHandler.Handle());
    otherHandler.Reset();
}

// World 값은 object 선언에만 들어간다(staticMesh 선언은 TypeMismatch — 값 그대로). 빈 handle World
// 값은 에셋 값을 가려 경고 없이 "객체 없음"이다(GetObject는 가려진 에셋 값). solo로
// 옮겨도(SetForceSolo) World 값이 남아 handler가 이어 받는다.
TEST(PlumeExport_WorldObjectRules) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle objects = rig.Spawn(SystemCookId(LoadObjectLow));
    const ObjectHandle hidden =
        rig.SpawnWith(ExportSystem(), StringView(), [&](EffectComponent& effect) noexcept {
            CHECK(effect.SetObject(HandlerName, AssetReference(rig)).IsOk());
        });
    const ObjectHandle moved = SpawnExport(rig, handler.Handle());
    Settle(rig);
    REQUIRE((rig.IsActive(objects) && rig.IsActive(hidden) && rig.IsActive(moved)));
    rig.On(objects, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SetWorldObject(MeshName, handler.Handle()).Error() == ErrorCode::TypeMismatch);
        // GetWorldObject 오류 규칙은 GetObject와 같다(9.15.4절): Object 등급 선언이라 성공이고,
        // World 값은 들어가지 않았으니 빈 handle이다.
        CHECK(effect.GetWorldObject(MeshName).Value().IsNull());
        REQUIRE(effect.SetWorldObject(ThingName, handler.Handle()).IsOk());
        CHECK(effect.GetWorldObject(ThingName).Value() == handler.Handle());
    });

    // 에셋 값 경고는 한 번 났다. 빈 World 값이 가린 뒤로는 더 나지 않는다.
    Frames(rig, SteadyFrames);
    const uint32 warned = logs.Count(LogLevel::Warning, AssetHandlerWarning);
    CHECK(warned == 1);
    ObjectHandle asset;
    rig.On(hidden, [&](EffectComponent& effect) noexcept {
        asset = effect.GetObject(HandlerName).Value();
        REQUIRE(effect.SetWorldObject(HandlerName, ObjectHandle{}).IsOk());
        CHECK(effect.GetWorldObject(HandlerName).Value().IsNull());
        CHECK(effect.GetObject(HandlerName).Value() == asset);
    });
    REQUIRE(!asset.IsNull());
    Frames(rig, SteadyFrames);
    CHECK(logs.Count(LogLevel::Warning, AssetHandlerWarning) == warned);

    const int32 before = Read(rig, handler.Handle()).calls;
    rig.On(moved,
           [&](EffectComponent& effect) noexcept { REQUIRE(effect.SetForceSolo(true).IsOk()); });
    Frames(rig, SteadyFrames);
    rig.On(moved, [&](EffectComponent& effect) noexcept {
        CHECK(effect.RequiresSolo());
        CHECK(effect.GetWorldObject(HandlerName).Value() == handler.Handle());
    });
    // 옮기는 프레임이 있어도 이어 받는다.
    CHECK(Read(rig, handler.Handle()).calls > before);
    Discard(rig, handler.Handle());
    handler.Reset();
}

// 다시 활성(Activate(true))은 warmup tick이 모은 값을 그 호출 끝에서 보낸다(tick을 기다리지 않음).
// warmup 없는 효과는 다음 tick까지 없다.
TEST(PlumeExport_WorldWarmup) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    RootRef<PlumeFixtureExportHandler> warmHandler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> plainHandler = NewHandler(rig);
    const ObjectHandle warm = SpawnExport(rig, warmHandler.Handle(), false, WarmupSystem());
    const ObjectHandle plain = SpawnExport(rig, plainHandler.Handle());
    Settle(rig);
    REQUIRE((rig.IsActive(warm) && rig.IsActive(plain)));
    const int32 warmBefore = Read(rig, warmHandler.Handle()).calls;
    const int32 plainBefore = Read(rig, plainHandler.Handle()).calls;
    rig.On(warm, [](EffectComponent& effect) noexcept { effect.Activate(true); });
    rig.On(plain, [](EffectComponent& effect) noexcept { effect.Activate(true); });
    REQUIRE((rig.IsActive(warm) && rig.IsActive(plain)));
    const Received warmed = Read(rig, warmHandler.Handle());
    CHECK(warmed.calls > warmBefore);
    CHECK(warmed.calls <= warmBefore + LoadExportWarmupTicks);
    CHECK(SameParticle(warmed.first));
    CHECK(Read(rig, plainHandler.Handle()).calls == plainBefore);
    REQUIRE(rig.Tick());
    CHECK(Read(rig, warmHandler.Handle()).calls == warmed.calls + 1);
    CHECK(Read(rig, plainHandler.Handle()).calls == plainBefore + 1);
    Discard(rig, warmHandler.Handle());
    warmHandler.Reset();
    Discard(rig, plainHandler.Handle());
    plainHandler.Reset();
}

// handler 안 다시 활성(warmup)의 호출은 바깥 비우기가 이어 꺼내 같은 tick에 간다(재진입 없음 —
// 활성 끝 DeliverDeferredCalls는 전달 중이라 무동작). 이미 꺼낸 그 효과의 이번 tick 호출도 잡은
// 값으로 간다.
TEST(PlumeExport_WorldWarmupInHandler) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    RootRef<PlumeFixtureExportHandler> warmHandler = NewHandler(rig);
    const ObjectHandle plain = SpawnExport(rig, handler.Handle());
    const ObjectHandle warm = SpawnExport(rig, warmHandler.Handle(), false, WarmupSystem());
    Settle(rig);
    REQUIRE((rig.IsActive(plain) && rig.IsActive(warm)));
    const int32 steady = Read(rig, warmHandler.Handle()).calls;
    REQUIRE(rig.Tick());
    REQUIRE(Read(rig, warmHandler.Handle()).calls == steady + 1);

    HookState state;
    state.rig = &rig;
    state.activateEffect = warm;
    SetHook(rig, handler.Handle(), &state);
    const int32 before = Read(rig, warmHandler.Handle()).calls;
    REQUIRE(rig.Tick());
    CHECK(state.fired == 1);
    CHECK(state.nestedDelivered);
    CHECK(rig.IsActive(warm));
    // 이번 tick 호출 하나 + warmup 호출(하나 이상)이다.
    const int32 after = Read(rig, warmHandler.Handle()).calls;
    CHECK(after >= before + 2);
    CHECK(after <= before + 1 + LoadExportWarmupTicks);
    SetHook(rig, handler.Handle(), nullptr);
    REQUIRE(rig.Tick());
    CHECK(Read(rig, warmHandler.Handle()).calls == after + 1);
    Discard(rig, handler.Handle());
    handler.Reset();
    Discard(rig, warmHandler.Handle());
    warmHandler.Reset();
}

// handler 안에서 World 정리가 일어나면 같은 비우기의 남은 호출은 부르지 않고 버린다(Info 로그 한
// 줄 — 버린 수). 보관함은 전달 끝까지 살아 있다가 그때 호스트와 함께 없어지고, 뒤 tick·전달은
// 무동작이다.
TEST(PlumeExport_WorldCleanupInHandler) {
    CookLoadRig rig;
    REQUIRE(rig.StartAssets(false, false, false, true) && rig.StartWorld());
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    RootRef<PlumeFixtureExportHandler> handler = NewHandler(rig);
    const ObjectHandle first = SpawnExport(rig, handler.Handle());
    const ObjectHandle second = SpawnExport(rig, handler.Handle());
    Settle(rig);
    REQUIRE((rig.IsActive(first) && rig.IsActive(second)));
    const int32 steady = Read(rig, handler.Handle()).calls;
    REQUIRE(rig.Tick());
    REQUIRE(Read(rig, handler.Handle()).calls == steady + 2);

    HookState state;
    state.rig = &rig;
    state.cleanup = true;
    SetHook(rig, handler.Handle(), &state);
    const int32 before = Read(rig, handler.Handle()).calls;
    CHECK(logs.Count(LogLevel::Info, DroppedInfo) == 0);
    REQUIRE(rig.Tick());
    // 첫 호출만 가고 둘째는 버린다.
    CHECK(Read(rig, handler.Handle()).calls == before + 1);
    CHECK(state.fired == 1);
    CHECK(logs.Count(LogLevel::Info, DroppedInfo) == 1);
    SetHook(rig, handler.Handle(), nullptr);
    PlumeWorldSubsystem* subsystem = rig.world->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(subsystem != nullptr);
    CHECK(subsystem->DeliverDeferredCalls().IsOk());
    Frames(rig, SteadyFrames);
    CHECK(Read(rig, handler.Handle()).calls == before + 1);
    CHECK(logs.Count(LogLevel::Info, DroppedInfo) == 1);
    Discard(rig, handler.Handle());
    handler.Reset();
}

} // namespace rocks::plume_effect_export_test

#endif
