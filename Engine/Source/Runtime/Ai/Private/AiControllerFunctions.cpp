#include "AiLog.h"

#include <Ai/AiControllerFunctions.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <World/World.h>

// AiController의 blackboard·behavior tree 함수다(UE AAIController — Docs/Design/AiRuntime 6.7절).
namespace rocks {

Result<void> InitializeBlackboard(World& world, ObjectHandle controller, ObjectHandle blackboard,
                                  SharedPtr<const BlackboardLayout> layout) noexcept {
    auto pawn = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.PawnHandle(); });
    if (!pawn) {
        Log::Error(LogBlackboard, "InitializeBlackboard: the controller is not an AI controller");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE check(BlackboardComp.GetOwner() == this).
    bool owned = false;
    ErrorCode failure = ErrorCode::None;
    auto initialized =
        world.With<BlackboardComponent>(blackboard, [&](BlackboardComponent& board) noexcept {
            owned = board.GetOwner() == controller;
            if (!owned) {
                return;
            }

            if (auto done = board.InitializeBlackboard(Move(layout)); !done) {
                failure = done.Error();
                return;
            }

            board.SetSelfActor(pawn.Value());
        });
    if (!initialized || !owned) {
        Log::Error(LogBlackboard,
                   "InitializeBlackboard: the blackboard component isn't owned by the controller");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    auto notified =
        world.With<AiController>(controller, [blackboard](AiController& value) noexcept {
            value.OnUsingBlackboard(blackboard);
        });
    (void)notified;
    return Result<void>::Success();
}

Result<ObjectHandle> UseBlackboard(World& world, ObjectHandle controller,
                                   SharedPtr<const BlackboardLayout> layout) noexcept {
    if (!layout) {
        Log::Info(LogBehaviorTree, "UseBlackboard: trying to use NULL Blackboard asset. Ignoring");
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    if (!world.Resolve<AiController>(controller)) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    ObjectHandle board = world.FindComponent<BlackboardComponent>(controller);
    bool initialize = false;
    if (board.IsNull()) {
        auto added = world.AddComponent<BlackboardComponent>(controller);
        if (!added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        board = added.Value();
        initialize = true;
    } else {
        auto current = world.With<BlackboardComponent>(
            board, [](BlackboardComponent& value) noexcept { return value.Layout(); });
        if (!current) {
            return Result<ObjectHandle>::Failure(current.Error());
        }

        if (!current.Value()) {
            initialize = true;
        } else if (current.Value()->Asset() != layout->Asset()) {
            // UE 문구 그대로다(Log 수준).
            Log::Info(LogBehaviorTree,
                      "UseBlackboard: requested blackboard {New} while already has {Current} "
                      "instantiated. Forcing new BB.",
                      layout->AssetName(), current.Value()->AssetName());
            initialize = true;
        }
    }

    ErrorCode failure = ErrorCode::None;
    if (initialize) {
        if (auto initialized = InitializeBlackboard(world, controller, board, Move(layout));
            !initialized) {
            failure = initialized.Error();
        }
    }

    // 초기화가 실패해도 UE처럼 controller blackboard로 둔다.
    auto assigned = world.With<AiController>(
        controller, [board](AiController& value) noexcept { return value.SetBlackboard(board); });
    if (!assigned) {
        return Result<ObjectHandle>::Failure(assigned.Error());
    }

    if (failure != ErrorCode::None) {
        return Result<ObjectHandle>::Failure(failure);
    }

    return Result<ObjectHandle>::Success(board);
}

Result<void> RunBehaviorTree(World& world, ObjectHandle controller,
                             SharedPtr<const BehaviorTreeTemplateSet> templates) noexcept {
    const BehaviorTreeTemplate* tree =
        templates && templates->TemplateCount() != 0 ? templates->Template(0) : nullptr;
    if (tree == nullptr) {
        Log::Warning(LogBehaviorTree, "RunBehaviorTree: Unable to run NULL behavior tree");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto current = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.Blackboard(); });
    if (!current) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 트리 blackboard가 있고 지금 blackboard가 없거나 호환이 아니면 바꾼다(UE).
    ObjectHandle board = current.Value();
    if (const SharedPtr<const BlackboardLayout>& treeBoard = tree->Blackboard()) {
        auto compatible =
            world.With<BlackboardComponent>(board, [&](BlackboardComponent& value) noexcept {
                return value.IsCompatibleWith(*treeBoard);
            });
        if (!compatible || !compatible.Value()) {
            auto used = UseBlackboard(world, controller, treeBoard);
            if (!used) {
                return Result<void>::Failure(used.Error());
            }

            board = used.Value();
        }
    }

    auto currentBrain = world.With<AiController>(
        controller, [](AiController& value) noexcept { return value.Brain(); });
    ObjectHandle brain = currentBrain ? currentBrain.Value() : ObjectHandle();
    if (brain.IsNull() || !world.Resolve<BehaviorTreeComponent>(brain)) {
        // UE 문구 그대로다(Log 수준).
        Log::Info(LogBehaviorTree, "RunBehaviorTree: spawning BehaviorTreeComponent..");
        auto added = world.AddComponent<BehaviorTreeComponent>(controller);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        brain = added.Value();
    }

    auto assigned = world.With<AiController>(
        controller, [brain](AiController& value) noexcept { return value.SetBrain(brain); });
    if (!assigned) {
        return Result<void>::Failure(assigned.Error());
    }

    // brain과 blackboard를 서로 알린다(UE BrainComponent·BlackboardComponent InitializeComponent).
    const bool boardIsBlackboard =
        !board.IsNull() && static_cast<bool>(world.Resolve<BlackboardComponent>(board));
    if (boardIsBlackboard) {
        auto cached =
            world.With<BlackboardComponent>(board, [brain](BlackboardComponent& value) noexcept {
                value.CacheBrainComponent(brain);
            });
        (void)cached;
    }

    return world.With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
        if (boardIsBlackboard) {
            value.CacheBlackboardComponent(board);
        }

        return value.StartTree(Move(templates), BtExecutionMode::Looped);
    });
}

} // namespace rocks
