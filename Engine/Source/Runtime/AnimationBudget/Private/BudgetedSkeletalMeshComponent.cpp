#include "AnimationBudgetClock.h"
#include "AnimationBudgetLog.h"

#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.generated.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr float BudgetMillisecondsPerNanosecond = 1.0e-6f;

} // namespace

BudgetedSkeletalMeshComponent::BudgetedSkeletalMeshComponent(Allocator& allocator) noexcept
    : SkeletalMeshComponent(allocator), workReductionChanged(allocator) {
    InitializeVisibilityBasedPoseTick(
        rocks::VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered);
}

Result<void>
BudgetedSkeletalMeshComponent::SetBudgetPriority(const AnimationBudgetPriority& priority) noexcept {
    if (!math::IsFinite(priority.significance)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    priority_ = priority;
    return Result<void>::Success();
}

void BudgetedSkeletalMeshComponent::RequestPoseNow() noexcept {
    if (budget_ == nullptr) {
        return;
    }

    const ObjectHandle leader = LeaderPoseComponent();
    if (leader.IsNull()) {
        isPoseRequested_ = true;
        return;
    }

    // leader가 이 클래스가 아니면 매 프레임 계산한다.
    (void)GetWorld().With<BudgetedSkeletalMeshComponent>(
        leader, [](BudgetedSkeletalMeshComponent& component) noexcept {
            component.isPoseRequested_ = component.budget_ != nullptr;
        });
}

void BudgetedSkeletalMeshComponent::OnStart() noexcept {
    SkeletalMeshComponent::OnStart();
    if (!autoRegister) {
        return;
    }

    // 전용 서버와 편집 World에는 배분기가 없다.
    auto* const budget = GetWorld().GetSubsystem<AnimationBudgetSubsystem>();
    if (budget == nullptr) {
        return;
    }

    if (auto registered = budget->Register(*this); !registered) {
        Log::Warning(LogAnimationBudget,
                     "A skeletal mesh was not registered with the animation budget and evaluates "
                     "its pose every frame ({Error})",
                     ErrorCodeName(registered.Error()));
    }
}

void BudgetedSkeletalMeshComponent::OnUnregister() noexcept {
    if (budget_ != nullptr) {
        budget_->Unregister(*this);
    }

    SkeletalMeshComponent::OnUnregister();
}

void BudgetedSkeletalMeshComponent::OnTick(const TickContext& context) noexcept {
    // 처리기가 Tick 안에서 등록을 풀 수 있다. 배분기는 World보다 먼저 사라지지 않는다.
    AnimationBudgetSubsystem* const budget = budget_;
    measuresEndPhysics_ = false;
    if (budget == nullptr || !budget->HasPlannedFrame()) {
        isPoseRequested_ = false;
        SkeletalMeshComponent::OnTick(context);
        return;
    }

    if (isPoseRequested_ && isStepPlanned_ && budgetStep_.mode != PoseUpdateMode::EveryFrame) {
        // 보간하지 않고 바로 보인다. 몇 프레임 동안의 움직임이 모션 벡터가 되지도 않는다.
        budgetStep_ = PoseUpdateStep{PoseUpdateMode::Hold, true, 1.0f};
        SetPoseUpdateStep(budgetStep_);
    }

    isPoseRequested_ = false;
    const bool measuresCost = isStepWaiting_ && isStepPlanned_ && budgetStep_.evaluatesPose &&
                              LoadedSkinnedMesh() != nullptr;
    isStepWaiting_ = false;

    const uint64 start = detail::AnimationBudgetNow();
    SkeletalMeshComponent::OnTick(context);
    const uint64 elapsed = detail::AnimationBudgetNow() - start;
    budget->AddSpentTime(elapsed);
    if (measuresCost && budget_ != nullptr) {
        costMs_ = static_cast<float>(elapsed) * BudgetMillisecondsPerNanosecond;
        isCostMeasured_ = true;
        measuresEndPhysics_ = true;
    }
}

void BudgetedSkeletalMeshComponent::OnEndPhysics() noexcept {
    AnimationBudgetSubsystem* const budget = budget_;
    if (budget == nullptr || !budget->HasPlannedFrame()) {
        SkeletalMeshComponent::OnEndPhysics();
        return;
    }

    const uint64 start = detail::AnimationBudgetNow();
    SkeletalMeshComponent::OnEndPhysics();
    const uint64 elapsed = detail::AnimationBudgetNow() - start;
    budget->AddSpentTime(elapsed);
    if (measuresEndPhysics_) {
        costMs_ += static_cast<float>(elapsed) * BudgetMillisecondsPerNanosecond;
        measuresEndPhysics_ = false;
    }
}

void BudgetedSkeletalMeshComponent::TakeBudgetStep(const PoseUpdateStep& step,
                                                   bool isPlanned) noexcept {
    const bool isOwed = isStepWaiting_ && isStepPlanned_ && budgetStep_.evaluatesPose;
    if (!isOwed || budgetStep_.mode != PoseUpdateMode::Hold) {
        budgetStep_ = step;
        budgetStep_.evaluatesPose |= isOwed;
    }

    isStepWaiting_ = true;
    isStepPlanned_ = isPlanned;
    SetPoseVisible(isPlanned);
    SetPoseUpdateStep(budgetStep_);
}

void BudgetedSkeletalMeshComponent::ReleaseBudgetStep() noexcept {
    budgetStep_ = {};
    isStepWaiting_ = false;
    isStepPlanned_ = false;
    SetPoseVisible(true);
    SetPoseUpdateStep(budgetStep_);
}

void BudgetedSkeletalMeshComponent::NotifyWorkReduction(bool reduced) noexcept {
    isWorkReduced_ = reduced;
    if (isNotifying_) {
        // 처리기가 등록을 풀었다. 남은 처리기가 옛 값을 나중에 받지 않게 바깥에서 다시 알린다.
        return;
    }

    isNotifying_ = true;
    World& world = GetWorld();
    bool told = reduced;
    do {
        told = isWorkReduced_;
        workReductionChanged.Broadcast(EventContext{world.Objects(), world.Access(), Handle()},
                                       told);
    } while (told != isWorkReduced_);

    isNotifying_ = false;
}

} // namespace rocks
