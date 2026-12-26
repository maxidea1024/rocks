#pragma once

#include "GameplayInteractionTestSupport.h"

#include <Ai/Tests/BtMoveTestSupport.h>

#include <GameplayInteractions/Ai/AiTaskUseSmartObject.h>
#include <GameplayInteractions/Ai/SmartObjectMoveTarget.h>
#include <GameplayInteractions/Ai/UseSmartObjectSetup.h>
#include <SmartObjects/SmartObjectSlotEntrance.generated.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>

// 자리까지 걸어가는 AI 시험의 공용 환경이다(Docs/Design/SmartObject 6.6절): navmesh 바닥에 선
// AI(AgentScene)와, 그 AI가 자리를 쓰는 task 하나와 그 알림의 기록(UseTask).
namespace rocks::interaction_test {

using test::ai_bt_run::bt_move_test::AgentFeet;
using test::ai_bt_run::bt_move_test::AgentStatus;
using test::ai_bt_run::bt_move_test::BrainOf;
using test::ai_bt_run::bt_move_test::MoveAgent;
using test::ai_bt_run::bt_move_test::MoveDistance2D;
using test::ai_bt_run::bt_move_test::MoveFrameLimit;
using test::ai_bt_run::bt_move_test::MoveLineY;
using test::ai_bt_run::bt_move_test::MoveOffNavmeshHeight;
using test::ai_bt_run::bt_move_test::MoveStartFrames;
using test::ai_bt_run::bt_move_test::MoveVolumeScale;
using test::ai_bt_run::bt_move_test::NodeStatus;
using test::ai_bt_run::bt_move_test::SpawnMoveAgent;

// AI가 처음 선 곳, 자리, 자리의 입구다. 객체는 원점에 있다.
inline constexpr Vec3d AgentStart(-100.0, MoveLineY, 0.0);
inline constexpr Vec3d SlotPlace(300.0, MoveLineY, 0.0);
inline constexpr Vec3d EntrancePlace(200.0, MoveLineY, 0.0);
// 도착한 자리와 목표 사이의 상한(cm)이다. 이동은 기본 허용 반경 5에 agent 반경 34의 1.05배를 더한
// 곳에서 끝난다.
inline constexpr double ArrivedDistance = 45.0;

// 윗면이 z 0인 navmesh 바닥이 있는 InteractionScene이다.
struct AgentScene : InteractionScene {
    static constexpr double FloorHalf = 1000.0;
    static constexpr double FloorHalfZ = 10.0;
    static constexpr int SettleFrames = 3;

    AgentScene() noexcept {
        world.config.registerTypes = &test::ai_bt_run::bt_move_test::RegisterMoveNodeTestTypes;
    }

    // SlotPlace에 자리를 더한다. 입구는 EntrancePlace에 있다.
    SmartObjectSlotDefinition& AddSeat(bool entrance = true) noexcept {
        SmartObjectSlotDefinition& slot = definition.AddSlot(SlotPlace);
        if (entrance) {
            definition.AddData<SmartObjectSlotEntrance>(slot).offset = EntrancePlace - SlotPlace;
        }

        return slot;
    }

    // 자리를 더하지 않았으면 AddSeat한 뒤 World를 열고, 바닥과 AI를 둔다.
    bool OpenWithAgent() noexcept {
        if (definition.slotCount == 0) {
            static_cast<void>(AddSeat());
        }

        if (!Open() || !PlaceFloor() || !BuildNavMesh()) {
            return false;
        }

        agent = SpawnMoveAgent(world.Current(), AgentStart);
        if (agent.pawn.IsNull() || agent.pathFollowing.IsNull()) {
            return false;
        }

        // 바닥에 닿은 채로 걷는다. 충돌을 끄면 크기가 없는 agent가 되어 navmesh에서 자리를 찾지
        // 못한다.
        const auto passable = world.Current().With<CapsuleComponent>(
            world.RootOf(agent.pawn), [](CapsuleComponent& capsule) noexcept {
                return capsule.SetCollisionResponseToAllChannels(CollisionResponse::Ignore).IsOk();
            });
        return passable && passable.Value() && world.Frames(SettleFrames);
    }

    bool PlaceFloor() noexcept {
        World& current = world.Current();
        const ObjectHandle floor = world.Spawn<Actor>();
        auto box = current.AddComponent<BoxComponent>(floor);
        if (!box) {
            return false;
        }

        const auto placed =
            current.With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
                return value.SetBoxExtent(Vec3d(FloorHalf, FloorHalf, FloorHalfZ)).IsOk() &&
                       value.SetRelativeLocation(Vec3d(0.0, 0.0, -FloorHalfZ)).IsOk();
            });
        const auto rooted = current.With<Actor>(floor, [&](Actor& value) noexcept {
            return value.SetRootComponent(box.Value()).IsOk();
        });
        return placed && placed.Value() && rooted && rooted.Value();
    }

    bool BuildNavMesh() noexcept {
        World& current = world.Current();
        const auto volume = current.SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d{}, MoveVolumeScale)));
        if (!volume) {
            return false;
        }

        // 시험 World에는 NoCollision profile이 없어 경계 상자의 충돌을 직접 끈다.
        const auto passable = current.With<BoxComponent>(
            world.RootOf(volume.Value()), [](BoxComponent& box) noexcept {
                return box.SetCollisionEnabled(CollisionEnabled::NoCollision).IsOk();
            });
        return passable && passable.Value() &&
               current.GetSubsystem<NavigationWorldSubsystem>()->Rebuild().IsOk() &&
               world.Frames(SettleFrames);
    }

    // AI가 place에 도착해 있는지다.
    bool IsAgentAt(const Vec3d& place) noexcept {
        return MoveDistance2D(AgentFeet(world.Current(), agent), place) < ArrivedDistance;
    }

    MoveAgent agent;
};

// 자리를 쓰는 task 하나와 그 알림의 기록이다. scene보다 먼저 없앤다.
struct UseTask {
    // 끝이 알려지기를 기다리는 frame이다.
    static constexpr int EndFrames = 5;
    static constexpr usize OrderBytes = 16;

    explicit UseTask(AgentScene& owner) noexcept : scene(owner) {
    }

    ~UseTask() {
        // 알림이 이 기록보다 오래 살지 않게 한다.
        if (task && !task->IsFinished()) {
            task->RequestAbort();
        }
    }

    UseTask(const UseTask&) = delete;
    UseTask& operator=(const UseTask&) = delete;

    // made의 알림을 기록한다.
    bool Watch(SharedPtr<AiTaskUseSmartObject> made) noexcept {
        task = Move(made);
        return task->moveToFailed.TryAddLambda([this]() noexcept { Note('M'); }) &&
               task->succeeded.TryAddLambda([this]() noexcept { Note('S'); }) &&
               task->failed.TryAddLambda([this]() noexcept { Note('F'); }) &&
               task->finished.TryAddLambda([this]() noexcept { Note('D'); });
    }

    // setup으로 만들어 시작한다.
    bool Start(const UseSmartObjectSetup& setup) noexcept {
        auto made =
            AiTaskUseSmartObject::UseSmartObject(scene.world.Current(), scene.agent.ai, setup);
        slot = setup.claim.slot;
        if (!made || !Watch(Move(made.Value()))) {
            return false;
        }

        task->ReadyForActivation();
        return true;
    }

    // slot을 Normal로 예약해 moveTo로 시작한다.
    bool Start(SmartObjectSlotHandle target, SmartObjectMoveTarget moveTo,
               bool lockAiLogic = true) noexcept {
        UseSmartObjectSetup setup;
        setup.claim = scene.Claim(target);
        setup.moveTo = moveTo;
        setup.lockAiLogic = lockAiLogic;
        return setup.claim.IsSet() && Start(setup);
    }

    bool Ended() const noexcept {
        return notes != 0 && order[notes - 1] == 'D';
    }

    // 알림이 순서까지 expected인지다. M은 moveToFailed, S는 succeeded, F는 failed, D는 finished다.
    bool Notes(StringView expected) const noexcept {
        return StringView(order, notes) == expected;
    }

    void Note(char kind) noexcept {
        if (notes == OrderBytes) {
            platform::Fatal("Too many smart object task events for the test log");
        }

        order[notes++] = kind;
        stateAtEnd = scene.StateOf(slot);
        succeededAtEnd = task->WasSuccessful();
    }

    AgentScene& scene;
    SharedPtr<AiTaskUseSmartObject> task;
    SmartObjectSlotHandle slot;
    char order[OrderBytes] = {};
    usize notes = 0;
    // 마지막 알림 때의 자리와 결과다.
    SmartObjectSlotState stateAtEnd = SmartObjectSlotState::Occupied;
    bool succeededAtEnd = false;
};

} // namespace rocks::interaction_test
