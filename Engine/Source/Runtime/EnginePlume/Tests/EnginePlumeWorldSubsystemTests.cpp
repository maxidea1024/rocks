#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeSimulationHost.h>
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

// PU5h2 PlumeWorldSubsystem 시험이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.3·8.22.11절, 시험 목록 8.22.10절): phase 묶음, 실행 중
// 강등과 프레임 경계 옮기기, phase 바꾸기(PUD168), 완료 알림(무리 안 모으기·무리 밖 바로), 빈 묶음
// 정리와 낡은 handle, World 끝 정리, 소유자 변환을 본다.
namespace engine_plume_world_subsystem_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 PrePhysicsPhase = 0;
constexpr uint32 PostPhysicsPhase = 1;
constexpr uint32 LateUpdatePhase = 2;
constexpr uint32 PreRenderPhase = 3;
constexpr uint32 OutOfRangePhase = PlumePhaseCount;
// 탐침 subsystem의 tick 함수 번호다(PostPhysics·PreRender — Plume 항목 뒤 priority).
constexpr uint8 ProbePostPhysics = 0;
constexpr uint8 ProbePreRender = 1;
constexpr int32 ProbePriority = 1;
constexpr usize ProbeFunctionCount = 2;
constexpr Vec3d OwnerLocation = Vec3d(120.0, -45.0, 300.0);
constexpr int32 CompleteState = static_cast<int32>(PlumeExecutionState::Complete);
constexpr Vec3d ZeroScale = Vec3d(0.0, 0.0, 0.0);
constexpr const char* TransformWarning =
    "Plume effect of {System} keeps its previous transform: the owner world transform is not "
    "usable ({Error})";

// 시험 동안 공유 실행 데이터와 탐침 동작을 담는다.
struct ProbeState {
    PlumeWorldSubsystem* plume = nullptr;
    SharedPtr<const PlumeSystemRuntimeData> data;
    // 탐침 tick 함수가 부를 동작이다(phase 탐침 번호 — 한 번 부르고 비운다).
    void (*actions[ProbeFunctionCount])() = {nullptr, nullptr};
};

ProbeState probe;

// 완료 알림 기록이다.
struct CompleteLog {
    uint32 count = 0;
    ObjectHandle component;
    PlumeEffectHandle effect;
    uint64 activation = 0;
    bool removeInCallback = false;
    Result<void> removeResult = Result<void>::Success();
    // 참이면 받는 함수 안에서 같은 데이터 효과를 PrePhysics로 더한다.
    bool addInCallback = false;
    PlumeEffectHandle added;
    uint32 addedPlaced = 0;
    // 둘 다 있으면 받는 함수가 알림 받은 효과가 아닌 쪽을 지운다.
    PlumeEffectHandle pairA;
    PlumeEffectHandle pairB;
    // PlumePhaseCount가 아니면 받는 함수가 알림 받은 효과의 phase를 바꾼다.
    uint32 phaseInCallback = PlumePhaseCount;
    Result<void> phaseResult = Result<void>::Success();
};

CompleteLog completed;

void OnComplete(World&, ObjectHandle component, PlumeEffectHandle effect,
                uint64 activation) noexcept {
    ++completed.count;
    completed.component = component;
    completed.effect = effect;
    completed.activation = activation;
    if (completed.removeInCallback) {
        completed.removeResult = probe.plume->RemoveEffect(effect);
    }

    if (completed.addInCallback) {
        auto added = probe.plume->AddEffect(probe.data, PrePhysicsPhase, {}, {});
        if (added) {
            completed.added = added.Value();
            completed.addedPlaced = probe.plume->PlacedPhase(added.Value()).Value();
        }
    }

    if (!completed.pairA.IsNull() && !completed.pairB.IsNull()) {
        completed.removeResult = probe.plume->RemoveEffect(
            effect == completed.pairA ? completed.pairB : completed.pairA);
    }

    if (completed.phaseInCallback < PlumePhaseCount) {
        completed.phaseResult = probe.plume->SetEffectPhase(effect, completed.phaseInCallback);
    }
}

// Plume phase 항목 뒤(같은 단계, 늦은 priority)에서 동작을 부르는 subsystem이다.
class Prober final : public WorldSubsystem {
public:
    void PostInitialize(World& world) noexcept override {
        TickFunctionSettings post;
        post.phase = TickPhase::PostPhysics;
        post.priority = ProbePriority;
        TickFunctionSettings render;
        render.phase = TickPhase::PreRender;
        render.priority = ProbePriority;
        registered = world.RegisterSubsystemTickFunction(*this, ProbePostPhysics, post).IsOk() &&
                     world.RegisterSubsystemTickFunction(*this, ProbePreRender, render).IsOk();
    }

    void OnTickFunction(World&, uint8 function, const TickContext&) noexcept override {
        if (function < ProbeFunctionCount && probe.actions[function] != nullptr) {
            void (*action)() = probe.actions[function];
            probe.actions[function] = nullptr;
            action();
        }
    }

    static inline bool registered = false;
};

// 효과 소유 Actor다(소유자 변환 시험).
class EffectHostActor final : public Actor {
    ROCKS_NATIVE_TYPE(EffectHostActor, Actor, 0x6a1f3c9e52d84b07ull, 0xb48e2d71c05a39f6ull)

public:
    explicit EffectHostActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

const WorldSubsystemType PlumeWorldTypes[] = {
    PlumeWorldSubsystem::Type(),
    MakeSubsystemType<WorldSubsystem, Prober>("Prober"),
};

// WorldSubsystemTickFunctionTests.cpp의 Fixture와 같은 수명 순서다. Playing World와 데이터를 연다.
struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        auto token = RegisterNativeClass<EffectHostActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
        }

        WorldDesc desc;
        desc.name = "PlumeTest";
        desc.context = {0x504c554d45ull, 5};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(PlumeWorldTypes);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        Prober::registered = false;
        probe = ProbeState{};
        completed = CompleteLog{};
        started = registered && world && world->Initialize().IsOk() && world->BeginPlay().IsOk();
        if (started) {
            probe.plume = world->GetSubsystem<PlumeWorldSubsystem>();
            probe.data = source.Make();
        }
    }

    ~Fixture() {
        probe = ProbeState{};
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    PlumeEffectHandle Add(uint32 phase, const PlumeEffectOwner& owner = {}) noexcept {
        auto added = probe.plume->AddEffect(probe.data, phase, owner, PlumeInstanceSimSettings{});
        Need(static_cast<bool>(added), "Plume effect was not added");
        return added.Value();
    }

    bool Tick() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    RuntimeSource source;
};

// 같은 데이터·phase 효과는 한 묶음이고 phase가 다르면 묶음이 따로다. 묶음은 제 phase 항목에서
// 프레임마다 한 번 돌고 프레임 끝에 호스트 프레임이 닫힌다.
TEST(EnginePlume_SubsystemPhaseBatches) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    const PlumeEffectHandle first = fixture.Add(PrePhysicsPhase);
    const PlumeEffectHandle second = fixture.Add(PrePhysicsPhase);
    const PlumeEffectHandle late = fixture.Add(LateUpdatePhase);
    CHECK(plume.EffectCount() == 3);
    REQUIRE(plume.BatchCount() == 2);
    CHECK(plume.PhaseOf(0) == PrePhysicsPhase);
    CHECK(plume.PhaseOf(1) == LateUpdatePhase);
    CHECK(plume.Batch(0)->TickGroup() == PrePhysicsPhase);
    CHECK(plume.Batch(1)->TickGroup() == LateUpdatePhase);
    CHECK(plume.FindInstance(first)->Batch() == plume.Batch(0));
    CHECK(plume.FindInstance(second)->Batch() == plume.Batch(0));
    CHECK(plume.FindInstance(late)->Batch() == plume.Batch(1));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(plume.Batch(0)->TickCount() == 2);
    CHECK(plume.Batch(1)->TickCount() == 2);
    CHECK(!plume.Host()->IsFrameOpen());
    CHECK(plume.EffectPhase(late).Value() == LateUpdatePhase);
    CHECK(plume.PlacedPhase(late).Value() == LateUpdatePhase);
}

// 이미 돈 phase에 더한 효과는 다음 phase에, 마지막 phase 뒤면 PrePhysics에 놓인다. 놓인 phase가
// 원하는 phase와 다르면 프레임 끝(PreRender 항목)이나 다음 phase 항목 0 처음에 옮겨지고, 빈 묶음은
// 프레임 끝에 지워진다.
TEST(EnginePlume_SubsystemDemotion) {
    Fixture fixture;
    REQUIRE(fixture.started);
    REQUIRE(Prober::registered);
    PlumeWorldSubsystem& plume = *probe.plume;
    static PlumeEffectHandle early;
    static PlumeEffectHandle last;
    static PlumeEffectHandle afterLast;
    static uint32 earlyPlaced = 0;
    static uint32 lastPlaced = 0;
    static uint32 afterLastPlaced = 0;
    probe.actions[ProbePostPhysics] = []() noexcept {
        early = probe.plume->AddEffect(probe.data, PrePhysicsPhase, {}, {}).Value();
        last = probe.plume->AddEffect(probe.data, PreRenderPhase, {}, {}).Value();
        earlyPlaced = probe.plume->PlacedPhase(early).Value();
        lastPlaced = probe.plume->PlacedPhase(last).Value();
    };
    probe.actions[ProbePreRender] = []() noexcept {
        afterLast = probe.plume->AddEffect(probe.data, PostPhysicsPhase, {}, {}).Value();
        afterLastPlaced = probe.plume->PlacedPhase(afterLast).Value();
    };
    REQUIRE(fixture.Tick());
    // PostPhysics 항목이 돈 뒤: PrePhysics 효과는 LateUpdate로 강등, PreRender 효과는 그대로.
    CHECK(earlyPlaced == LateUpdatePhase);
    CHECK(lastPlaced == PreRenderPhase);
    // PreRender 항목 뒤: 남은 phase가 없어 PrePhysics.
    CHECK(afterLastPlaced == PrePhysicsPhase);
    // 프레임 끝 옮기기는 PreRender 항목 안(탐침보다 앞)이라 early만 옮겨졌다.
    CHECK(plume.PlacedPhase(early).Value() == PrePhysicsPhase);
    CHECK(plume.PlacedPhase(afterLast).Value() == PrePhysicsPhase);
    CHECK(plume.FindInstance(early)->Batch() == plume.FindInstance(afterLast)->Batch());
    // LateUpdate 묶음은 비어 지워졌다(PrePhysics·PreRender 둘).
    CHECK(plume.BatchCount() == 2);

    // 다음 프레임 phase 항목 0 처음에 afterLast가 원하는 PostPhysics로 옮겨진다.
    REQUIRE(fixture.Tick());
    CHECK(plume.PlacedPhase(afterLast).Value() == PostPhysicsPhase);
    CHECK(plume.FindInstance(afterLast)->Batch()->TickGroup() == PostPhysicsPhase);
    CHECK(plume.BatchCount() == 3);
}

// 늦어지는 phase 바꾸기는 놓인 phase가 아직 돌지 않았으면 바로, 이미 돌았으면 다음 경계에서
// 옮긴다(PUD168). 빨라지는 바꾸기는 프레임 끝에 옮긴다.
TEST(EnginePlume_SubsystemSetEffectPhase) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    static PlumeEffectHandle ran;
    static PlumeEffectHandle pending;
    static PlumeEffectHandle earlier;
    static uint32 ranPlaced = 0;
    static uint32 pendingPlaced = 0;
    static uint32 earlierPlaced = 0;
    // 첫 프레임 전(아무 phase도 돌지 않음)에는 늦어지는 바꾸기가 바로 옮긴다.
    ran = fixture.Add(PrePhysicsPhase);
    pending = fixture.Add(LateUpdatePhase);
    earlier = fixture.Add(PreRenderPhase);
    const PlumeEffectHandle before = fixture.Add(PrePhysicsPhase);
    REQUIRE(plume.SetEffectPhase(before, PostPhysicsPhase));
    CHECK(plume.PlacedPhase(before).Value() == PostPhysicsPhase);
    probe.actions[ProbePostPhysics] = []() noexcept {
        // PrePhysics는 이미 돌았다 — 옮기지 않는다(같은 프레임 두 번 tick 막기).
        (void)probe.plume->SetEffectPhase(ran, LateUpdatePhase);
        // LateUpdate는 아직이다 — 바로 PreRender로.
        (void)probe.plume->SetEffectPhase(pending, PreRenderPhase);
        // 빨라짐 — 프레임 끝까지 그대로.
        (void)probe.plume->SetEffectPhase(earlier, PrePhysicsPhase);
        ranPlaced = probe.plume->PlacedPhase(ran).Value();
        pendingPlaced = probe.plume->PlacedPhase(pending).Value();
        earlierPlaced = probe.plume->PlacedPhase(earlier).Value();
    };
    REQUIRE(fixture.Tick());
    CHECK(ranPlaced == PrePhysicsPhase);
    CHECK(pendingPlaced == PreRenderPhase);
    CHECK(earlierPlaced == PreRenderPhase);
    CHECK(plume.EffectPhase(ran).Value() == LateUpdatePhase);
    // ran은 이번 프레임에 한 번만 돌았다(PostPhysics에 놓인 before와 같은 tick 수).
    CHECK(plume.FindInstance(ran)->TickCount() == plume.FindInstance(before)->TickCount());
    CHECK(plume.PlacedPhase(ran).Value() == LateUpdatePhase);
    CHECK(plume.PlacedPhase(earlier).Value() == PrePhysicsPhase);
    CHECK(plume.SetEffectPhase(ran, OutOfRangePhase).Error() == ErrorCode::InvalidArgument);
}

// 무리 tick 안의 완료는 모아 두었다가 무리가 돈 뒤 활성 번호와 함께 보낸다(받는 함수 안
// RemoveEffect가 된다). 무리 밖 완료(Deactivate(true))는 바로 보낸다.
TEST(EnginePlume_SubsystemCompletion) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    PlumeEffectOwner owner;
    owner.onComplete = &OnComplete;
    const PlumeEffectHandle inGroup = fixture.Add(PrePhysicsPhase, owner);
    // 더하기가 활성 1이다.
    REQUIRE(plume.BeginEffectActivation(inGroup).Value() == 2);
    REQUIRE(plume.BeginEffectActivation(inGroup).Value() == 3);
    REQUIRE(fixture.Tick());
    CHECK(completed.count == 0);
    REQUIRE(plume.FindInstance(inGroup)->Users().SetInt("User.State", CompleteState));
    completed.removeInCallback = true;
    completed.addInCallback = true;
    REQUIRE(fixture.Tick());
    CHECK(completed.count == 1);
    CHECK(completed.effect == inGroup);
    CHECK(completed.activation == 3);
    CHECK(completed.removeResult.IsOk());
    CHECK(plume.FindInstance(inGroup) == nullptr);
    // PrePhysics가 돈 뒤 보내므로 받는 함수 안에서 더한 효과는 다음 phase에 놓인다.
    CHECK(!completed.added.IsNull());
    CHECK(completed.addedPlaced == PostPhysicsPhase);
    CHECK(plume.EffectPhase(completed.added).Value() == PrePhysicsPhase);

    completed = CompleteLog{};
    const PlumeEffectHandle outside = fixture.Add(PrePhysicsPhase, owner);
    REQUIRE(fixture.Tick());
    REQUIRE(plume.BeginEffectActivation(outside).Value() == 2);
    plume.FindInstance(outside)->Deactivate(true);
    CHECK(completed.count == 1);
    CHECK(completed.effect == outside);
    CHECK(completed.activation == 2);
}

// 같은 무리에서 함께 끝난 두 효과 중 먼저 알림 받은 쪽이 다른 쪽을 지우면 남은 알림은 버린다.
TEST(EnginePlume_SubsystemDroppedNotice) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    PlumeEffectOwner owner;
    owner.onComplete = &OnComplete;
    completed.pairA = fixture.Add(PrePhysicsPhase, owner);
    completed.pairB = fixture.Add(PrePhysicsPhase, owner);
    REQUIRE(plume.FindInstance(completed.pairA)->Users().SetInt("User.State", CompleteState));
    REQUIRE(plume.FindInstance(completed.pairB)->Users().SetInt("User.State", CompleteState));
    REQUIRE(fixture.Tick());
    CHECK(completed.count == 1);
    CHECK(completed.removeResult.IsOk());
    CHECK(plume.EffectCount() == 1);
}

// 무리 밖 완료 알림 안의 phase 바꾸기는 호스트가 알림 중이라 그 자리에서 옮기지 못하고 다음
// 경계(phase 항목 0 처음)에 옮긴다.
TEST(EnginePlume_SubsystemPhaseInNotice) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    PlumeEffectOwner owner;
    owner.onComplete = &OnComplete;
    const PlumeEffectHandle effect = fixture.Add(PrePhysicsPhase, owner);
    completed.phaseInCallback = LateUpdatePhase;
    plume.FindInstance(effect)->Deactivate(true);
    REQUIRE(completed.count == 1);
    CHECK(completed.phaseResult.IsOk());
    CHECK(plume.EffectPhase(effect).Value() == LateUpdatePhase);
    CHECK(plume.PlacedPhase(effect).Value() == PrePhysicsPhase);
    REQUIRE(fixture.Tick());
    CHECK(plume.PlacedPhase(effect).Value() == LateUpdatePhase);
    CHECK(plume.FindInstance(effect)->Batch()->TickGroup() == LateUpdatePhase);
}

// 데이터가 다르면 같은 phase라도 묶음이 따로다. 이미터 추정 기록은 같은 데이터의 phase 묶음이
// 나눠 쓰고 마지막 묶음과 함께 지워진다.
TEST(EnginePlume_SubsystemEstimatesAndData) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    RuntimeSource otherSource;
    SharedPtr<const PlumeSystemRuntimeData> other = otherSource.Make();
    const PlumeEffectHandle early = fixture.Add(PrePhysicsPhase);
    const PlumeEffectHandle late = fixture.Add(PreRenderPhase);
    auto separate = plume.AddEffect(other, PrePhysicsPhase, {}, {});
    REQUIRE(separate);
    CHECK(plume.BatchCount() == 3);
    CHECK(plume.FindInstance(separate.Value())->Batch() != plume.FindInstance(early)->Batch());
    const ParticleAllocationEstimate* shared = plume.FindEstimate(*probe.data, 0);
    REQUIRE(shared != nullptr);
    CHECK(plume.FindEstimate(*other, 0) != nullptr);
    CHECK(plume.FindEstimate(*other, 0) != shared);
    CHECK(plume.FindEstimate(*probe.data, probe.data->emitters.Size()) == nullptr);
    // 프레임이 닫혀 있어 빈 묶음은 바로 지워진다.
    REQUIRE(plume.RemoveEffect(early));
    CHECK(plume.BatchCount() == 2);
    CHECK(plume.FindEstimate(*probe.data, 0) == shared);
    REQUIRE(plume.RemoveEffect(late));
    CHECK(plume.BatchCount() == 1);
    CHECK(plume.FindEstimate(*probe.data, 0) == nullptr);
    REQUIRE(plume.RemoveEffect(separate.Value()));
    CHECK(plume.FindEstimate(*other, 0) == nullptr);
    CHECK(plume.BatchCount() == 0);
}

// 게임 pause 중에는 phase 항목이 돌지 않아 호스트 프레임이 열리지 않고 묶음이 돌지 않는다.
TEST(EnginePlume_SubsystemPausedFrame) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    (void)fixture.Add(PrePhysicsPhase);
    REQUIRE(fixture.Tick());
    const uint32 ticks = plume.Batch(0)->TickCount();
    fixture.world->SetPaused(true);
    REQUIRE(fixture.Tick());
    CHECK(plume.Batch(0)->TickCount() == ticks);
    CHECK(!plume.Host()->IsFrameOpen());
    fixture.world->SetPaused(false);
    REQUIRE(fixture.Tick());
    CHECK(plume.Batch(0)->TickCount() == ticks + 1);
}

// 지운 효과의 handle은 낡고, 빈 묶음은 프레임이 닫혀 있으면 바로 지워진다. 잘못된 인자 오류.
TEST(EnginePlume_SubsystemRemoveAndStale) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    const PlumeEffectHandle effect = fixture.Add(PostPhysicsPhase);
    REQUIRE(plume.RemoveEffect(effect));
    CHECK(plume.EffectCount() == 0);
    // 프레임이 닫혀 있으면 빈 묶음은 바로 지워진다.
    CHECK(plume.BatchCount() == 0);
    CHECK(plume.FindInstance(effect) == nullptr);
    CHECK(plume.RemoveEffect(effect).Error() == ErrorCode::StaleHandle);
    CHECK(plume.SetEffectPhase(effect, PrePhysicsPhase).Error() == ErrorCode::StaleHandle);
    CHECK(plume.BeginEffectActivation(effect).Error() == ErrorCode::StaleHandle);
    CHECK(plume.EffectPhase(effect).Error() == ErrorCode::StaleHandle);
    CHECK(plume.FindInstance(PlumeEffectHandle{}) == nullptr);

    // 같은 자리를 다시 써도 옛 handle은 낡은 채다.
    const PlumeEffectHandle reused = fixture.Add(PostPhysicsPhase);
    CHECK(reused.index == effect.index);
    CHECK(!(reused == effect));
    CHECK(plume.FindInstance(effect) == nullptr);
    CHECK(plume.FindInstance(reused) != nullptr);
    CHECK(plume.AddEffect(probe.data, OutOfRangePhase, {}, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(plume.AddEffect(SharedPtr<const PlumeSystemRuntimeData>(), PrePhysicsPhase, {}, {})
              .Error() == ErrorCode::InvalidArgument);
}

// World 끝 정리 뒤 효과·묶음·호스트가 없고, handle은 낡고, 효과를 더할 수 없다.
TEST(EnginePlume_SubsystemCleanup) {
    Fixture fixture;
    REQUIRE(fixture.started);
    PlumeWorldSubsystem& plume = *probe.plume;
    const PlumeEffectHandle effect = fixture.Add(PrePhysicsPhase);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit));
    CHECK(plume.IsCleanedUp());
    CHECK(plume.Host() == nullptr);
    CHECK(plume.BatchCount() == 0);
    CHECK(plume.EffectCount() == 0);
    CHECK(plume.FindInstance(effect) == nullptr);
    CHECK(plume.AddEffect(probe.data, PrePhysicsPhase, {}, {}).Error() == ErrorCode::ShuttingDown);
    for (uint8 phase = 0; phase < PlumePhaseCount; ++phase) {
        CHECK(!fixture.world->IsSubsystemTickFunctionRegistered(plume, phase));
    }
}

// 소유자가 SceneComponent면 phase 항목이 그 world 변환을 인스턴스에 넣는다.
TEST(EnginePlume_SubsystemOwnerTransform) {
    Fixture fixture;
    REQUIRE(fixture.started);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<EffectHostActor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(OwnerLocation);
    }));
    PlumeEffectOwner owner;
    owner.component = root.Value();
    const PlumeEffectHandle effect = fixture.Add(PostPhysicsPhase, owner);
    REQUIRE(fixture.Tick());
    CHECK(probe.plume->FindInstance(effect)->GetTransform().translation == OwnerLocation);
}

// 소유자 world 변환을 TRS로 나눌 수 없으면(0 scale) 앞 변환을 두고 경고를 효과마다 한 번 낸다.
TEST(EnginePlume_SubsystemOwnerTransformFailure) {
    Fixture fixture;
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    World& world = *fixture.world;
    auto actor = world.SpawnActor<EffectHostActor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    PlumeEffectOwner owner;
    owner.component = root.Value();
    const PlumeEffectHandle effect = fixture.Add(PostPhysicsPhase, owner);
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(OwnerLocation);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return scene.SetRelativeScale(ZeroScale);
    }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(probe.plume->FindInstance(effect)->GetTransform().translation == OwnerLocation);
    CHECK(logs.Count(TransformWarning) == 1);
}

} // namespace engine_plume_world_subsystem_tests_file
