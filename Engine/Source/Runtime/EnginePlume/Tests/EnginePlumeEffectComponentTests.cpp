#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>

#include "EnginePlumeTestSupport.h"

// PU5h3a EffectComponent 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절): 자동 활성, 활성 차례(UE Activate 1–8단계), 완료는
// 한 번(systemFinished), 자동 파괴, 같은 데이터 묶음, SetSystem·데이터 바뀜, subsystem 없는 World,
// 미룬 필드 경고, 실효 phase, 일시정지, 등록 해제와 재초기화를 본다.
namespace engine_plume_effect_component_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr const char* UserStateName = "User.State";
// Deactivate 전·뒤에 도는 프레임 수다.
constexpr uint32 WarmFrames = 5;
constexpr int32 FirstSeedOffset = 7;
constexpr int32 SecondSeedOffset = 9;
constexpr int32 UnusableWarmupTicks = -1;
constexpr double BoundsExtent = 50.0;
constexpr int32 CompleteState = static_cast<int32>(PlumeExecutionState::Complete);
constexpr AssetId SystemAsset{Guid{0x504c554d45534631ull, 1}};
constexpr AssetId OtherAsset{Guid{0x504c554d45534631ull, 2}};
constexpr AssetId ThirdAsset{Guid{0x504c554d45534631ull, 3}};
constexpr const char* NoSystemWarning =
    "Effect component was not activated: it has no Plume system";
constexpr const char* DeferredWarning =
    "Effect component field {Field} is not used yet (stage {Stage}); its value has no effect";
constexpr const char* WarmupWarning = "Effect warmup override ({Count} ticks of {Delta} s) is not "
                                      "usable; the system warmup runs instead";
constexpr const char* BoundsWarning =
    "Effect fixed bounds were not used ({Error}): they are not finite or min > max";
constexpr const char* NotDestroyedWarning =
    "Completed effect component was not destroyed ({Error})";

// 빈 override 항목 하나인 목록이다(SetSystem의 resetOverrides 시험 — 이름 검사는 활성 때).
Array<PlumeStoredParameter> OneBlankOverride(Allocator& allocator) noexcept {
    Array<PlumeStoredParameter> overrides(allocator);
    Need(static_cast<bool>(overrides.TryEmplaceBack(allocator)), "override was not added");
    return overrides;
}

// 효과 컴포넌트를 담는 Actor다.
class EffectTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(EffectTestActor, Actor, 0x2b7e91d4c6a3f058ull, 0x9d14e7a2b5c80f63ull)

public:
    explicit EffectTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// OnTick을 받는 부착 부모다(UsePrerequisites 선행 — 단계는 World::SetTickPhase로 바꾼다).
class TickParentComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(TickParentComponent, SceneComponent, 0x7c3a5e19f2d84b60ull,
                      0xa6f0129d3e7b5c48ull)

public:
    explicit TickParentComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().tick = true;
    }
};

// OnLateTick도 받는 부착 부모다(Late hook이면 LateUpdate와 비교).
class LateParentComponent final : public SceneComponent {
    ROCKS_NATIVE_TYPE(LateParentComponent, SceneComponent, 0x41d8b2e6a97c3f05ull,
                      0xe2950c7a1b6f48d3ull)

public:
    explicit LateParentComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
        PrimaryTick().lateTick = true;
    }
};

const WorldSubsystemType PlumeWorldTypes[] = {
    PlumeWorldSubsystem::Type(),
};

// EnginePlumeWorldSubsystemTests.cpp의 Fixture와 같은 수명 순서다. withPlume이 거짓이면
// PlumeWorldSubsystem 없는 World를 연다. dedicatedServer가 참이면 전용 서버 World다(PUD454 —
// PlumeWorldSubsystem::Type()을 넣어도 생성 판정이 거른다).
struct Fixture {
    explicit Fixture(bool withPlume = true, bool dedicatedServer = false) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterEnginePlumeTypes(modules).IsOk();
        auto actor = RegisterNativeClass<EffectTestActor>(types);
        auto tickParent = RegisterNativeClass<TickParentComponent>(types);
        auto lateParent = RegisterNativeClass<LateParentComponent>(types);
        registered = registered && actor.IsOk() && tickParent.IsOk() && lateParent.IsOk();
        if (registered) {
            actorToken = actor.Value();
            tickParentToken = tickParent.Value();
            lateParentToken = lateParent.Value();
        }

        WorldDesc desc;
        desc.name = "PlumeEffectTest";
        desc.context = {0x504c554d45ull, 6};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.isDedicatedServer = dedicatedServer;
        if (withPlume) {
            desc.subsystems = Span<const WorldSubsystemType>(PlumeWorldTypes);
        }

        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        started = registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        if (started) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            data = source.Make();
        }
    }

    ~Fixture() {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(lateParentToken).IsOk());
            CHECK(types.Unregister(tickParentToken).IsOk());
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // Actor 하나와 그 효과 컴포넌트를 만든다(시스템 없음 — 등록됨).
    ObjectHandle Spawn() noexcept {
        auto actor = world->SpawnActor<EffectTestActor>();
        Need(static_cast<bool>(actor), "effect actor was not spawned");
        auto component = world->AddComponent<EffectComponent>(actor.Value());
        Need(static_cast<bool>(component), "effect component was not added");
        return component.Value();
    }

    template <class Function>
    bool On(ObjectHandle component, Function&& function) noexcept {
        return world->With<EffectComponent>(component, Forward<Function>(function)).IsOk();
    }

    // 시스템 참조를 asset으로 두고 공유 값을 넣는다(로더 준비 대신 — 8.22.12절).
    bool Load(ObjectHandle component, AssetId asset,
              const SharedPtr<const PlumeSystemRuntimeData>& loaded) noexcept {
        bool applied = false;
        const bool reached = On(component, [&](EffectComponent& effect) noexcept {
            SoftObjectRef<PlumeSystem> reference(allocator);
            applied = reference.TryAssign(asset, StringView()).IsOk() &&
                      effect.SetSystem(reference).IsOk() &&
                      effect.ApplyLoadedSystem(asset, loaded).IsOk();
        });
        return reached && applied;
    }

    // systemFinished 받은 수를 finished에 센다.
    bool CountFinished(ObjectHandle component, uint32& finished) noexcept {
        bool added = false;
        const bool reached = On(component, [&](EffectComponent& effect) noexcept {
            added = effect.systemFinished
                        .TryAddLambda(
                            [&finished](WeakObjectRef<EffectComponent>) noexcept { ++finished; })
                        .IsOk();
        });
        return reached && added;
    }

    PlumeEffectHandle EffectOf(ObjectHandle component) noexcept {
        PlumeEffectHandle effect;
        (void)On(component, [&](EffectComponent& value) noexcept { effect = value.Effect(); });
        return effect;
    }

    bool IsActive(ObjectHandle component) noexcept {
        bool active = false;
        (void)On(component, [&](EffectComponent& value) noexcept { active = value.IsActive(); });
        return active;
    }

    bool Tick() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    TypeRegistrationToken tickParentToken;
    TypeRegistrationToken lateParentToken;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
};

// 등록된 컴포넌트는 준비가 끝나면 자동 활성한다(준비 전 활성 요청은 대기). 시작의 자동 활성은
// 이미 도는 효과를 그대로 둔다(6단계).
TEST(EnginePlume_EffectAutoActivate) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& effect) noexcept {
        SoftObjectRef<PlumeSystem> reference(fixture.allocator);
        REQUIRE(reference.TryAssign(SystemAsset, StringView()));
        REQUIRE(effect.SetSystem(reference));
        CHECK(effect.GetSystem().asset == SystemAsset);
        CHECK(!effect.IsActive());
        CHECK(effect.Effect().IsNull());
        CHECK(effect.IsComplete());
        REQUIRE(effect.ApplyLoadedSystem(SystemAsset, fixture.data));
        CHECK(effect.SystemData().Get() == fixture.data.Get());
        CHECK(effect.IsActive());
        CHECK(!effect.IsComplete());
        REQUIRE(effect.Instance() != nullptr);
        // 단계 6 조건(요청·실제 Active)이 서 있으므로 시작의 Activate(false)는 그대로 둔다.
        CHECK(effect.Instance()->RequestedExecutionState() == PlumeExecutionState::Active);
        CHECK(effect.Instance()->ActualExecutionState() == PlumeExecutionState::Active);
    }));
    const PlumeEffectHandle first = fixture.EffectOf(component);
    REQUIRE(!first.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.plume->EffectCount() == 1);
    CHECK(fixture.EffectOf(component) == first);
    CHECK(fixture.IsActive(component));
}

// 도는 효과에 reset 없는 활성은 아무것도 하지 않고, reset 활성은 같은 인스턴스를 처음부터 다시
// 돌린다.
TEST(EnginePlume_EffectActivateReset) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    float aged = 0.0f;
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        aged = value.Instance()->Age();
        value.Activate(false);
        CHECK(value.Instance()->Age() == aged);
        value.Activate(true);
        CHECK(value.Instance()->Age() == 0.0f);
        CHECK(value.IsActive());
    }));
    CHECK(aged > 0.0f);
    CHECK(fixture.EffectOf(component) == effect);
    CHECK(fixture.plume->EffectCount() == 1);
}

// 즉시 끄기는 완료를 한 번 알리고 인스턴스를 남긴다. 다시 활성하면 새 활성의 완료를 또 한 번
// 알린다.
TEST(EnginePlume_EffectDeactivateImmediate) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        value.DeactivateImmediate();
        CHECK(!value.IsActive());
        CHECK(value.IsComplete());
        value.DeactivateImmediate();
    }));
    CHECK(finished == 1);
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
    CHECK(!fixture.EffectOf(component).IsNull());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept { value.Activate(false); }));
    CHECK(fixture.IsActive(component));
    CHECK(finished == 1);
    REQUIRE(fixture.On(component,
                       [](EffectComponent& value) noexcept { value.DeactivateImmediate(); }));
    CHECK(finished == 2);
}

// 끈 뒤 다시 활성하면 같은 인스턴스가 다시 돈다.
TEST(EnginePlume_EffectDeactivateThenActivate) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Deactivate();
        CHECK(value.Instance()->RequestedExecutionState() != PlumeExecutionState::Active);
        value.Activate(false);
        CHECK(value.IsActive());
        CHECK(value.Instance()->RequestedExecutionState() == PlumeExecutionState::Active);
    }));
    CHECK(fixture.EffectOf(component) == effect);
}

// 시뮬레이션이 끝낸 효과(User.State)는 묶음 안 완료 알림으로 한 번만 끝난다.
TEST(EnginePlume_EffectCompleteInGroup) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
    CHECK(!fixture.IsActive(component));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
}

// 자동 파괴면 완료가 컴포넌트를 파괴한다.
TEST(EnginePlume_EffectAutoDestroy) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(
        fixture.On(component, [](EffectComponent& value) noexcept { value.autoDestroy = true; }));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    CHECK(!fixture.world->IsPendingDestroy(component));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    // PrePhysics 완료가 파괴를 요청하고 그 프레임 끝 정리가 컴포넌트와 인스턴스를 지운다.
    REQUIRE(fixture.Tick());
    CHECK(!fixture.On(component, [](EffectComponent&) noexcept {}));
    CHECK(fixture.plume->EffectCount() == 0);
}

// 같은 데이터의 두 컴포넌트는 한 묶음에서 돈다.
TEST(EnginePlume_EffectSharedBatch) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    REQUIRE(fixture.Load(first, SystemAsset, fixture.data));
    REQUIRE(fixture.Load(second, SystemAsset, fixture.data));
    CHECK(fixture.plume->EffectCount() == 2);
    REQUIRE(fixture.plume->BatchCount() == 1);
    CHECK(fixture.plume->FindInstance(fixture.EffectOf(first))->Batch() ==
          fixture.plume->FindInstance(fixture.EffectOf(second))->Batch());
}

// 활성 중 SetSystem은 인스턴스를 끝내고(완료 알림) 새 시스템 준비 뒤 다시 활성한다. override는
// resetOverrides가 참일 때만 비운다. 옛 요청의 늦은 준비는 받지 않는다.
TEST(EnginePlume_EffectSetSystem) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    const PlumeEffectHandle first = fixture.EffectOf(component);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        value.autoActivate = false;
        REQUIRE(value.AssignParameterOverrides(OneBlankOverride(fixture.allocator)));
        SoftObjectRef<PlumeSystem> other(fixture.allocator);
        REQUIRE(other.TryAssign(OtherAsset, StringView()));
        REQUIRE(value.SetSystem(other, false));
        CHECK(value.Effect().IsNull());
        CHECK(!value.SystemData());
        CHECK(value.ParameterOverrides().Size() == 1);
        CHECK(value.ApplyLoadedSystem(SystemAsset, fixture.data).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(value.ApplyLoadedSystem(OtherAsset, fixture.data));
        CHECK(value.IsActive());
        SoftObjectRef<PlumeSystem> third(fixture.allocator);
        REQUIRE(third.TryAssign(ThirdAsset, StringView()));
        REQUIRE(value.SetSystem(third));
        CHECK(value.ParameterOverrides().Size() == 0);
    }));
    CHECK(finished == 2);
    CHECK(fixture.plume->FindInstance(first) == nullptr);
    CHECK(fixture.plume->EffectCount() == 0);
}

// 공유 값이 바뀐 뒤 활성은 옛 인스턴스를 끝내고 새 인스턴스를 만든다(4단계).
TEST(EnginePlume_EffectDataChange) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    const PlumeEffectHandle first = fixture.EffectOf(component);
    const SharedPtr<const PlumeSystemRuntimeData> changed = fixture.source.Make();
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        REQUIRE(value.ApplyLoadedSystem(SystemAsset, changed));
        CHECK(value.Effect() == first);
        value.Activate(false);
        CHECK(value.IsActive());
        CHECK(value.Instance()->Batch() != nullptr);
    }));
    const PlumeEffectHandle second = fixture.EffectOf(component);
    CHECK(!(second == first));
    CHECK(finished == 1);
    CHECK(fixture.plume->FindInstance(first) == nullptr);
    CHECK(fixture.plume->EffectCount() == 1);
}

// 준비 결과 대조는 빈 asset·빈 공유 값·다른 asset을 받지 않는다.
TEST(EnginePlume_EffectApplyLoadedSystemErrors) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.ApplyLoadedSystem(SystemAsset, fixture.data).Error() ==
              ErrorCode::InvalidArgument);
        SoftObjectRef<PlumeSystem> reference(fixture.allocator);
        REQUIRE(reference.TryAssign(SystemAsset, StringView()));
        value.autoActivate = false;
        REQUIRE(value.SetSystem(reference));
        CHECK(value.ApplyLoadedSystem(AssetId{}, fixture.data).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.ApplyLoadedSystem(SystemAsset, SharedPtr<const PlumeSystemRuntimeData>())
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(value.ApplyLoadedSystem(OtherAsset, fixture.data).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(!value.SystemData());
        REQUIRE(value.ApplyLoadedSystem(SystemAsset, fixture.data));
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
    }));
}

// 시스템 없는 활성은 경고하고 인스턴스를 만들지 않는다.
TEST(EnginePlume_EffectNoSystem) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Activate(false);
        CHECK(!value.IsActive());
        CHECK(value.IsComplete());
        CHECK(value.Instance() == nullptr);
    }));
    CHECK(logs.Count(NoSystemWarning) == 1);
    CHECK(fixture.plume->EffectCount() == 0);
}

// PlumeWorldSubsystem 없는 World의 활성은 아무것도 하지 않고, 자동 파괴면 컴포넌트를 파괴한다.
TEST(EnginePlume_EffectNoSubsystem) {
    Fixture fixture(false);
    REQUIRE(fixture.started);
    REQUIRE(fixture.plume == nullptr);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        value.autoActivate = false;
        SoftObjectRef<PlumeSystem> reference(fixture.allocator);
        REQUIRE(reference.TryAssign(SystemAsset, StringView()));
        REQUIRE(value.SetSystem(reference));
        REQUIRE(value.ApplyLoadedSystem(SystemAsset, fixture.data));
        value.Activate(false);
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
    }));
    CHECK(!fixture.world->IsPendingDestroy(component));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.autoDestroy = true;
        value.Activate(false);
    }));
    CHECK(fixture.world->IsPendingDestroy(component));
}

// 전용 서버 World에는 PlumeWorldSubsystem이 생기지 않고(PUD454), 효과 컴포넌트를 든 Actor를 그대로
// 둘 수 있으며 자동 활성(로드 적용)·명시 활성 모두 경고 없이 아무것도 하지 않는다(UE NC 1324–1333).
// 클라이언트 World는 같은 생성 정보로 subsystem을 갖는다.
TEST(EnginePlume_EffectDedicatedServerWorld) {
    {
        Fixture client(true, false);
        REQUIRE(client.started);
        CHECK(client.plume != nullptr);
    }

    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    Fixture server(true, true);
    REQUIRE(server.started);
    REQUIRE(server.world->IsDedicatedServer());
    CHECK(server.plume == nullptr);
    CHECK(server.world->GetSubsystem<PlumeWorldSubsystem>() == nullptr);
    const ObjectHandle component = server.Spawn();
    // 준비가 낸 경고(시험 시스템 자료의 bounds 경고, profile 표 없는 World의 충돌 profile 경고)는
    // 세지 않는다. 아래 로드 적용·활성·tick이 경고를 더하지 않는지 본다.
    const uint32 setupWarnings = logs.WarningCount();
    REQUIRE(
        server.On(component, [](EffectComponent& value) noexcept { CHECK(value.autoActivate); }));
    REQUIRE(server.Load(component, SystemAsset, server.data));
    CHECK(!server.IsActive(component));
    REQUIRE(server.On(component, [](EffectComponent& value) noexcept {
        value.Activate(true);
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
    }));
    CHECK(server.Tick());
    CHECK(!server.IsActive(component));
    CHECK(!server.world->IsPendingDestroy(component));
    // 로더 없는 World의 시스템 요청 경고는 호스트 구성 문제라 프로세스에서 처음 한 번만 난다
    // (EffectComponent::RequestSystem — 이 시험이 그 처음이면 한 번). 시험 순서에 달렸으므로 뺀다.
    const uint32 loaderWarnings =
        logs.Count("Plume system {Asset} is not loaded: the world has no ComponentAssetLoader "
                   "bound to an AssetManager");
    CHECK(loaderWarnings <= 1);
    const uint32 warnings = logs.WarningCount() - loaderWarnings;
    if (warnings != setupWarnings) {
        logs.PrintWarnings(setupWarnings);
    }

    CHECK(warnings == setupWarnings);
}

// 아직 쓰지 않는 필드를 바꾸면 필드마다 한 번 경고하고, 실행 중 setter는 Unsupported다. 그리기
// 필드(renderingEnabled·maxTimeBeforeForceUpdateTransform)는 PU6c2부터 쓰므로 경고하지 않는다.
TEST(EnginePlume_EffectDeferredFields) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.renderingEnabled = false;
        value.maxTimeBeforeForceUpdateTransform = 1.0f;
        value.allowScalability = false;
    }));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Activate(true);
        value.Activate(true);
        CHECK(!value.IsRenderingEffective());
        CHECK(value.SetRenderingEnabled(true));
        CHECK(value.renderingEnabled);
        CHECK(value.IsRenderingEffective());
        CHECK(value.SetAllowScalability(true).Error() == ErrorCode::Unsupported);
        CHECK(!value.allowScalability);
    }));
    CHECK(logs.Count(DeferredWarning) == 1);
}

// 실효 phase(8.22.6절): ForceFirst·ForceLast·컴포넌트 tick 단계, 부착 부모 선행(없음·PrePhysics·
// PostPhysics·PreRender·Late hook), 효과가 그 phase 묶음에 놓인다.
TEST(EnginePlume_EffectPhase) {
    Fixture fixture;
    REQUIRE(fixture.started);
    World& world = *fixture.world;
    // 부모를 먼저 더한다(효과 컴포넌트가 부모들의 root가 되지 않게).
    auto actor = world.SpawnActor<EffectTestActor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<TickParentComponent>(actor.Value());
    REQUIRE(parent);
    auto lateParent = world.AddComponent<LateParentComponent>(actor.Value());
    REQUIRE(lateParent);
    auto added = world.AddComponent<EffectComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle component = added.Value();
    auto phaseOf = [&]() noexcept {
        uint32 phase = PlumePhaseCount;
        (void)fixture.On(component,
                         [&](EffectComponent& value) noexcept { phase = value.CalculatePhase(); });
        return phase;
    };
    auto setBehavior = [&](EffectTickBehavior behavior) noexcept {
        return fixture.On(component, [&](EffectComponent& value) noexcept {
            CHECK(value.SetTickBehavior(behavior));
        });
    };
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        (void)value.Detach();
        CHECK(value.Parent().IsNull());
    }));
    CHECK(phaseOf() == PlumePrePhysicsPhase);
    REQUIRE(setBehavior(EffectTickBehavior::ForceLast));
    CHECK(phaseOf() == PlumePreRenderPhase);
    REQUIRE(setBehavior(EffectTickBehavior::ForceFirst));
    CHECK(phaseOf() == PlumePrePhysicsPhase);
    REQUIRE(setBehavior(EffectTickBehavior::UseComponentTickGroup));
    CHECK(phaseOf() == PlumePrePhysicsPhase);
    REQUIRE(setBehavior(EffectTickBehavior::UsePrerequisites));
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.AttachTo(parent.Value()));
    }));
    CHECK(phaseOf() == PlumePostPhysicsPhase);
    REQUIRE(world.SetTickPhase(parent.Value(), TickPhase::PostPhysics));
    CHECK(phaseOf() == PlumeLateUpdatePhase);
    REQUIRE(world.SetTickPhase(parent.Value(), TickPhase::PreRender));
    CHECK(phaseOf() == PlumePreRenderPhase);
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    CHECK(fixture.plume->EffectPhase(fixture.EffectOf(component)).Value() == PlumePreRenderPhase);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(value.AttachTo(lateParent.Value()));
    }));
    CHECK(phaseOf() == PlumePreRenderPhase);
}

// 이번 프레임 데이터가 필요 없는 시스템은 tick 방식과 관계없이 맨 앞 phase다.
TEST(EnginePlume_EffectPhaseWithoutFrameData) {
    Fixture fixture;
    REQUIRE(fixture.started);
    fixture.source.system.requireCurrentFrameData = false;
    const SharedPtr<const PlumeSystemRuntimeData> early = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.SetTickBehavior(EffectTickBehavior::ForceLast));
        CHECK(value.CalculatePhase() == PlumePreRenderPhase);
    }));
    REQUIRE(fixture.Load(component, SystemAsset, early));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.CalculatePhase() == PlumePrePhysicsPhase);
    }));
    CHECK(fixture.plume->EffectPhase(fixture.EffectOf(component)).Value() == PlumePrePhysicsPhase);
}

// 일시정지는 인스턴스에 전해지고 활성이 푼다.
TEST(EnginePlume_EffectPauseClearedByActivate) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        REQUIRE(value.SetPaused(true));
        CHECK(value.IsPaused());
        CHECK(value.Instance()->IsPaused());
        value.Activate(true);
        CHECK(!value.IsPaused());
        CHECK(!value.Instance()->IsPaused());
    }));
}

// 컴포넌트 파괴(등록 해제)는 인스턴스를 지우고 완료를 알리되 다시 파괴하지 않는다.
TEST(EnginePlume_EffectUnregister) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.autoDestroy = true;
        CHECK(value.Destroy());
    }));
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
    CHECK(fixture.plume->EffectCount() == 0);
    CHECK(logs.Count(NotDestroyedWarning) == 0);
}

// 재초기화는 인스턴스를 지우고 새로 만든다(새 handle, 옛 활성 완료 한 번).
TEST(EnginePlume_EffectReinitialize) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    const PlumeEffectHandle first = fixture.EffectOf(component);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.ReinitializeSystem();
        CHECK(value.IsActive());
    }));
    const PlumeEffectHandle second = fixture.EffectOf(component);
    CHECK(!second.IsNull());
    CHECK(!(second == first));
    CHECK(finished == 1);
    CHECK(fixture.plume->EffectCount() == 1);
}

// 돌 이미터가 없는 시스템은 활성 호출 안에서 끝난다: 새 인스턴스·기존 인스턴스 모두 돌아온 뒤
// 완료를 한 번 알린다(PUD171).
TEST(EnginePlume_EffectCompleteDuringActivate) {
    Fixture fixture;
    REQUIRE(fixture.started);
    fixture.source.options.firstEnabled = false;
    const SharedPtr<const PlumeSystemRuntimeData> idle = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, idle));
    CHECK(finished == 1);
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        CHECK(!value.IsActive());
        CHECK(value.IsComplete());
        CHECK(!value.Effect().IsNull());
        value.Activate(true);
        CHECK(!value.IsActive());
    }));
    CHECK(finished == 2);
}

// 활성 호출 안에서 끝난 자동 파괴 컴포넌트는 파괴 요청된다.
TEST(EnginePlume_EffectCompleteDuringActivateAutoDestroy) {
    Fixture fixture;
    REQUIRE(fixture.started);
    fixture.source.options.firstEnabled = false;
    const SharedPtr<const PlumeSystemRuntimeData> idle = fixture.source.Make();
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(
        fixture.On(component, [](EffectComponent& value) noexcept { value.autoDestroy = true; }));
    REQUIRE(fixture.Load(component, SystemAsset, idle));
    CHECK(fixture.world->IsPendingDestroy(component));
}

// World 끝 정리 뒤(subsystem 정리됨) 활성은 인스턴스를 만들지 않는다.
TEST(EnginePlume_EffectActivateAfterWorldEnd) {
    Fixture fixture;
    REQUIRE(fixture.started);
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit));
    REQUIRE(fixture.plume->IsCleanedUp());
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        value.autoActivate = false;
        SoftObjectRef<PlumeSystem> reference(fixture.allocator);
        REQUIRE(reference.TryAssign(SystemAsset, StringView()));
        REQUIRE(value.SetSystem(reference));
        REQUIRE(value.ApplyLoadedSystem(SystemAsset, fixture.data));
    }));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Activate(false);
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
    }));
    CHECK(fixture.plume->EffectCount() == 0);
}

// Deactivate는 시스템이 끝날 때까지 활성으로 남고(요청 Inactive — 끝내기는 시스템 스크립트 몫,
// 8.17절), 끝나면 완료를 한 번 알린다. 시험 시스템은 User.State로 끝을 흉내 낸다.
TEST(EnginePlume_EffectDeactivateUntilComplete) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    for (uint32 frame = 0; frame < WarmFrames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.Deactivate();
        CHECK(value.IsActive());
        CHECK(!value.IsComplete());
        CHECK(value.Instance()->RequestedExecutionState() == PlumeExecutionState::Inactive);
    }));
    for (uint32 frame = 0; frame < WarmFrames; ++frame) {
        REQUIRE(fixture.Tick());
    }

    CHECK(finished == 0);
    CHECK(fixture.IsActive(component));
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
    CHECK(!fixture.IsActive(component));
    REQUIRE(fixture.Tick());
    CHECK(finished == 1);
}

// 컴포넌트 값은 새 인스턴스에 설정으로, 기존 인스턴스에 setter로 들어간다. 쓸 수 없는 warmup
// override는 활성마다 한 번 경고한다(PUD176 — 무효 고정 경계는 setter가 거절하므로 리플렉션 쓰기
// 경로로 EnginePlumeEffectTimeTests.cpp가 본다).
TEST(EnginePlume_EffectInstanceValues) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        value.randomSeedOffset = FirstSeedOffset;
        value.warmupOverride = EffectWarmupOverride{UnusableWarmupTicks, 1.0f / 15.0f};
    }));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    CHECK(logs.Count(WarmupWarning) == 1);
    CHECK(logs.Count(BoundsWarning) == 0);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->RandomSeedOffset() == FirstSeedOffset);
        value.randomSeedOffset = SecondSeedOffset;
        value.warmupOverride.Reset();
        CHECK(value.SetSystemFixedBounds(
            Box<double>{Vec3d(-BoundsExtent, -BoundsExtent, -BoundsExtent),
                        Vec3d(BoundsExtent, BoundsExtent, BoundsExtent)}));
        value.ResetSystem();
        CHECK(value.Instance()->RandomSeedOffset() == SecondSeedOffset);
    }));
    CHECK(logs.Count(WarmupWarning) == 1);
    CHECK(logs.Count(BoundsWarning) == 0);
}

// ResetSystem은 같은 인스턴스를 처음부터 다시 돌린다.
TEST(EnginePlume_EffectResetSystem) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.Tick());
    const PlumeEffectHandle effect = fixture.EffectOf(component);
    REQUIRE(fixture.On(component, [](EffectComponent& value) noexcept {
        CHECK(value.Instance()->Age() > 0.0f);
        value.ResetSystem();
        CHECK(value.Instance()->Age() == 0.0f);
        CHECK(value.IsActive());
    }));
    CHECK(fixture.EffectOf(component) == effect);
}

// 준비 전 활성 요청은 준비 뒤 이어 하고, 준비 전 SetSystem은 그 요청을 활성으로 본다.
TEST(EnginePlume_EffectActivateBeforeReady) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        value.autoActivate = false;
        SoftObjectRef<PlumeSystem> first(fixture.allocator);
        REQUIRE(first.TryAssign(SystemAsset, StringView()));
        REQUIRE(value.SetSystem(first));
        value.Activate(true);
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
        SoftObjectRef<PlumeSystem> other(fixture.allocator);
        REQUIRE(other.TryAssign(OtherAsset, StringView()));
        REQUIRE(value.SetSystem(other));
        REQUIRE(value.ApplyLoadedSystem(OtherAsset, fixture.data));
        CHECK(value.IsActive());
        CHECK(!value.Effect().IsNull());
    }));
}

// 빈 참조 SetSystem은 인스턴스를 끝내고(완료 한 번) 활성·override 비우기·경고를 하지 않는다.
TEST(EnginePlume_EffectSetEmptySystem) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    const ObjectHandle component = fixture.Spawn();
    uint32 finished = 0;
    REQUIRE(fixture.CountFinished(component, finished));
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        REQUIRE(value.AssignParameterOverrides(OneBlankOverride(fixture.allocator)));
        REQUIRE(value.SetSystem(SoftObjectRef<PlumeSystem>(fixture.allocator)));
        CHECK(!value.IsActive());
        CHECK(value.Effect().IsNull());
        CHECK(value.ParameterOverrides().Size() == 1);
    }));
    CHECK(finished == 1);
    CHECK(logs.Count(NoSystemWarning) == 0);
    CHECK(fixture.plume->EffectCount() == 0);
}

// 완료 받는 함수가 다시 활성하면 재초기화 안에서도 새 인스턴스가 남는다(PUD177).
TEST(EnginePlume_EffectActivateInFinished) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    const PlumeEffectHandle first = fixture.EffectOf(component);
    bool reactivated = false;
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        REQUIRE(value.systemFinished.TryAddLambda(
            [&fixture, &reactivated, component](WeakObjectRef<EffectComponent>) noexcept {
                if (reactivated) {
                    return;
                }

                reactivated = true;
                (void)fixture.On(component,
                                 [](EffectComponent& self) noexcept { self.Activate(false); });
            }));
        value.ReinitializeSystem();
        CHECK(value.IsActive());
        REQUIRE(value.Instance() != nullptr);
        CHECK(!value.IsComplete());
    }));
    CHECK(reactivated);
    CHECK(!(fixture.EffectOf(component) == first));
    CHECK(fixture.plume->FindInstance(first) == nullptr);
    CHECK(fixture.plume->EffectCount() == 1);
}

// 완료 받는 함수가 컴포넌트를 파괴해도 된다.
TEST(EnginePlume_EffectDestroyInFinished) {
    Fixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, SystemAsset, fixture.data));
    REQUIRE(fixture.On(component, [&](EffectComponent& value) noexcept {
        REQUIRE(value.systemFinished.TryAddLambda(
            [&fixture, component](WeakObjectRef<EffectComponent>) noexcept {
                (void)fixture.On(component,
                                 [](EffectComponent& self) noexcept { (void)self.Destroy(); });
            }));
        CHECK(value.Instance()->Users().SetInt(UserStateName, CompleteState));
    }));
    REQUIRE(fixture.Tick());
    CHECK(!fixture.On(component, [](EffectComponent&) noexcept {}));
    CHECK(fixture.plume->EffectCount() == 0);
}

} // namespace engine_plume_effect_component_tests_file
