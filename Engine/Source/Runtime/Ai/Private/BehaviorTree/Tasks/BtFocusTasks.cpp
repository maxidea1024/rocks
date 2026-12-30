#include "../../AiLog.h"
#include "../BtNodeText.h"
#include "../BtSpatialRules.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeRotateToFace.h"

#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRotateToFaceBlackboardEntry.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiFocusPriority.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// 바라보기 task다(UE UBTTask_RotateToFaceBBEntry — Docs/Design/AiRuntime 8.13절).
namespace rocks {

namespace {

// 회전 대상의 focal point를 그 방향으로 두는 거리(cm)다(UE 10000).
constexpr double BtRotateFocalDistance = 10000.0;

// 거의 0인 벡터 판정 허용 값이다(UE IsNearlyZero 기본 KINDA_SMALL_NUMBER).
constexpr double BtRotateNearlyZero = 1.e-4;

// UE CalculateAngleDifferenceDot: 어느 쪽이든 거의 0이면 1(이미 바라봄), 아니면 XY 각의 cos.
double AngleDifferenceDot(const Vec3d& a, const Vec3d& b) noexcept {
    return a.IsNearlyZero(BtRotateNearlyZero) || b.IsNearlyZero(BtRotateNearlyZero)
               ? 1.0
               : bt_spatial::CosineAngle2D(a, b);
}

// Pawn 위치·앞 방향이다(controller나 Pawn이 없으면 거짓).
bool PawnPose(World& world, ObjectHandle controller, ObjectHandle& pawn, Vec3d& location,
              Vec3d& forward) noexcept {
    auto handle = world.With<rocks::AiController>(
        controller, [](rocks::AiController& value) noexcept { return value.PawnHandle(); });
    if (!handle || handle.Value().IsNull()) {
        return false;
    }

    const Optional<Vec3d> at = bt_spatial::LiveActorLocation(world, handle.Value());
    if (!at.HasValue()) {
        return false;
    }

    pawn = handle.Value();
    location = at.Value();
    forward = bt_spatial::ActorForward(world, pawn);
    return true;
}

} // namespace

BtTaskRotateToFaceBlackboardEntry::BtTaskRotateToFaceBlackboardEntry(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator) {
    (void)nodeName.TryAssign("Rotate to face BB entry");
    precision.defaultValue = 10.0f;
    (void)blackboardKey.AddObjectFilter(TypeIdOf<Actor>());
    (void)blackboardKey.AddVectorFilter();
    (void)blackboardKey.AddRotatorFilter();
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskRotateToFaceBlackboardEntry::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    if (auto selected = context.ResolveKeySelector(blackboardKey, resolved); !selected) {
        return Created::Failure(selected.Error());
    }

    ValueOrBlackboardKeyFloat angle = precision;
    (void)angle.ResolveKey(context, "precision");
    String keyName(context.NodeAllocator());
    if (auto named = bt_text::AppendSelectorName(context, resolved, keyName); !named) {
        return Created::Failure(named.Error());
    }

    return context.MakeNode<BtRuntimeRotateToFace>(
        resolved.SelectedKeyId(), resolved.SelectedKeyKind(), angle, Move(keyName));
}

BtRuntimeRotateToFace::BtRuntimeRotateToFace(BlackboardKey key, BlackboardKeyKind kind,
                                             const ValueOrBlackboardKeyFloat& precision,
                                             String keyName) noexcept
    : key_(key), kind_(kind), precision_(precision), keyName_(Move(keyName)) {
    notifyTick_ = true;
}

void BtRuntimeRotateToFace::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                             BtMemoryInit reason) const noexcept {
    (void)owner;
    BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Initialize(memory, reason);
    if (reason == BtMemoryInit::Initialize) {
        state.Reset();
    }
}

BtNodeResult BtRuntimeRotateToFace::ExecuteTask(BehaviorTreeComponent& owner,
                                                uint8* memory) const noexcept {
    // UE ExecuteTask.
    const ObjectHandle controller = owner.AiOwner();
    if (controller.IsNull() || !owner.HasWorld()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    ObjectHandle pawn;
    Vec3d pawnLocation;
    Vec3d forward;
    if (!PawnPose(world, controller, pawn, pawnLocation, forward)) {
        return BtNodeResult::Failed;
    }

    BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Get(memory);
    state.Reset();
    const double precisionDot = bt_spatial::HalfAngleDot(precision_.GetValue(owner));
    ObjectHandle targetActor;
    Optional<Vec3d> targetLocation;
    Optional<Vec3d> direction;
    auto read = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        if (kind_ == BlackboardKeyKind::Object) {
            const ObjectHandle object = blackboard.GetValueAsObject(key_);
            const Optional<Vec3d> at = bt_spatial::LiveActorLocation(world, object);
            if (at.HasValue()) {
                targetActor = object;
                targetLocation = at;
            }
        } else if (kind_ == BlackboardKeyKind::Vector) {
            const Vec3d at = blackboard.GetValueAsVector(key_);
            if (IsValidAiLocation(at)) {
                targetLocation = at;
            }
        } else if (kind_ == BlackboardKeyKind::Rotator) {
            const Rotator<double> rotation = blackboard.GetValueAsRotator(key_);
            if (IsValidAiRotation(rotation)) {
                direction = rotation.Vector();
            }
        }
    });
    if (!read) {
        return BtNodeResult::Failed;
    }

    const Vec3d toTarget = direction.HasValue()        ? direction.Value()
                           : targetLocation.HasValue() ? targetLocation.Value() - pawnLocation
                                                       : Vec3d::Zero();
    if (!direction.HasValue() && !targetLocation.HasValue()) {
        return BtNodeResult::Failed;
    }

    if (AngleDifferenceDot(forward, toTarget) >= precisionDot) {
        return BtNodeResult::Succeeded;
    }

    // focus를 Gameplay 칸에 둔다(회전 대상은 그 방향 먼 점).
    auto focused =
        world.With<rocks::AiController>(controller, [&](rocks::AiController& value) noexcept {
            if (!targetActor.IsNull()) {
                state.focusActorSet = targetActor;
                state.actorSet = true;
                return value.SetFocus(targetActor, AiFocusPriority::Gameplay);
            }

            const Vec3d focal = direction.HasValue()
                                    ? pawnLocation + direction.Value() * BtRotateFocalDistance
                                    : targetLocation.Value();
            state.focusLocationSet = focal;
            return value.SetFocalPoint(focal, AiFocusPriority::Gameplay);
        });
    if (!focused) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) task ({Node}) could not set the AI focus: {Error}",
                     OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(focused.Error()));
        state.Reset();
        return BtNodeResult::Failed;
    }

    return BtNodeResult::InProgress;
}

void BtRuntimeRotateToFace::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                                     float deltaSeconds) const noexcept {
    // UE TickTask.
    (void)deltaSeconds;
    const ObjectHandle controller = owner.AiOwner();
    ObjectHandle pawn;
    Vec3d pawnLocation;
    Vec3d forward;
    if (controller.IsNull() ||
        !PawnPose(owner.GetWorld(), controller, pawn, pawnLocation, forward)) {
        FinishLatentTask(owner, BtNodeResult::Failed);
        return;
    }

    auto focal = owner.GetWorld().With<rocks::AiController>(
        controller, [](rocks::AiController& value) noexcept {
            return value.FocalPointForPriority(AiFocusPriority::Gameplay);
        });
    if (!focal || !focal.Value().HasValue()) {
        CleanUp(owner, memory);
        FinishLatentTask(owner, BtNodeResult::Failed);
        return;
    }

    if (AngleDifferenceDot(forward, focal.Value().Value() - pawnLocation) >=
        bt_spatial::HalfAngleDot(precision_.GetValue(owner))) {
        CleanUp(owner, memory);
        FinishLatentTask(owner, BtNodeResult::Succeeded);
    }
}

void BtRuntimeRotateToFace::CleanUp(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
    // UE CleanUp: 자기가 둔 focus가 그대로일 때만 지운다.
    const BtFocusMemory& state = BtNodeMemory<BtFocusMemory>::Get(memory);
    auto cleared = owner.GetWorld().With<rocks::AiController>(
        owner.AiOwner(), [&](rocks::AiController& value) noexcept {
            bool same = false;
            if (state.actorSet) {
                same =
                    value.FocusActorForPriority(AiFocusPriority::Gameplay) == state.focusActorSet;
            } else {
                const Optional<Vec3d> focal =
                    value.FocalPointForPriority(AiFocusPriority::Gameplay);
                same = focal.HasValue() && focal.Value() == state.focusLocationSet;
            }

            if (same) {
                value.ClearFocus(AiFocusPriority::Gameplay);
            }
        });
    (void)cleared;
}

BtNodeResult BtRuntimeRotateToFace::AbortTask(BehaviorTreeComponent& owner,
                                              uint8* memory) const noexcept {
    if (!owner.AiOwner().IsNull()) {
        CleanUp(owner, memory);
    }

    return BtNodeResult::Aborted;
}

Result<void> BtRuntimeRotateToFace::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, keyName_.View(), out);
}

Result<void> BtRuntimeRotateToFace::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                          const uint8* memory,
                                                          String& out) const noexcept {
    // UE DescribeRuntimeValues의 각 줄.
    (void)memory;
    const ObjectHandle controller = owner.AiOwner();
    ObjectHandle pawn;
    Vec3d pawnLocation;
    Vec3d forward;
    if (controller.IsNull() || !owner.HasWorld() ||
        !PawnPose(owner.GetWorld(), controller, pawn, pawnLocation, forward)) {
        return out.TryAppend("Controller or Pawn is NULL");
    }

    auto focal = owner.GetWorld().With<rocks::AiController>(
        controller, [](rocks::AiController& value) noexcept {
            return value.FocalPointForPriority(AiFocusPriority::Gameplay);
        });
    if (!focal || !focal.Value().HasValue()) {
        return out.TryAppend("FocalPoint is an Invalid Location");
    }

    const double cosine = AngleDifferenceDot(forward, focal.Value().Value() - pawnLocation);
    return value_or_key::AppendFormatted(
        out, "Current angle: {:.2f}",
        math::RadiansToDegrees(math::Acos(math::Clamp(cosine, -1.0, 1.0))));
}

} // namespace rocks
