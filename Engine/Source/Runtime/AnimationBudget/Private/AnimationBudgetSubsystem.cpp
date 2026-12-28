#include "AnimationBudgetLog.h"
#include "AnimationBudgetSettings.h"
#include "AnimationBudgetState.h"
#include "AnimationBudgetTrace.h"

#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.generated.h>
#include <AnimationBudget/BudgetedSkeletalMeshComponent.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AnimationBudgetSubsystem)

namespace rocks {

namespace {

constexpr uint8 BudgetTickFunction = 0;
// 같은 단계의 Actor와 컴포넌트보다 먼저 돈다.
constexpr int32 BudgetTickPriority = NumericLimits<int32>::Min();
// 마지막으로 보인 뒤 이만큼은 화면에 있는 것으로 본다(UE와 같다).
constexpr double BudgetSeenSeconds = 1.0;
constexpr double MillisecondsPerBudgetNanosecond = 1.0e-6;

bool ShouldCreateBudgetSubsystem(const void* owner) noexcept {
    return WorldSubsystemGameOnly(owner) && !static_cast<const World*>(owner)->IsDedicatedServer();
}

PoseUpdateStep BudgetStepOf(const AnimationBudgetEntry& entry) noexcept {
    PoseUpdateStep step;
    if (entry.startsFresh) {
        // Hold는 계산한 프레임까지의 움직임을 버린다.
        step.mode = PoseUpdateMode::Hold;
        return step;
    }

    if (entry.rate == 1) {
        return step;
    }

    const bool interpolates =
        entry.interpolates && entry.presence == AnimationBudgetPresence::OnScreen;
    step.mode = interpolates ? PoseUpdateMode::Interpolate : PoseUpdateMode::Hold;
    step.evaluatesPose = entry.evaluatesPose;
    step.blend = interpolates ? entry.blend : 1.0f;
    return step;
}

// 화면 밖에서도 pose가 필요하다고 정해져 있는지다.
bool NeedsPoseOffScreen(const SkeletalMeshComponent& component) noexcept {
    switch (component.VisibilityBasedPoseTick()) {
    case VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones:
        return true;
    case VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying:
        return component.IsShowingAnimationCompositions();
    default:
        return false;
    }
}

} // namespace

AnimationBudgetSubsystem::AnimationBudgetSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

AnimationBudgetSubsystem::~AnimationBudgetSubsystem() noexcept = default;

WorldSubsystemType AnimationBudgetSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AnimationBudgetSubsystem>();
    type.name = "AnimationBudget";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<AnimationBudgetSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &ShouldCreateBudgetSubsystem;
    return type;
}

Result<void> AnimationBudgetSubsystem::Initialize(World& world) noexcept {
    auto state =
        UniquePtr<detail::AnimationBudgetState>::TryMake(allocator_, allocator_, world, *this);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    world_ = &world;
    return Result<void>::Success();
}

void AnimationBudgetSubsystem::PostInitialize(World& world) noexcept {
    TickFunctionSettings settings;
    settings.phase = TickPhase::PrePhysics;
    settings.priority = BudgetTickPriority;
    if (auto registered = world.RegisterSubsystemTickFunction(*this, BudgetTickFunction, settings);
        !registered) {
        Log::Error(LogAnimationBudget,
                   "The animation budget does not run in this world: its tick function was not "
                   "registered ({Error})",
                   ErrorCodeName(registered.Error()));
    }

    state_->debugText.Attach();
}

void AnimationBudgetSubsystem::PreDeinitialize(World& world) noexcept {
    static_cast<void>(world);
    state_->debugText.Detach();
    if (isDistributing_) {
        // 카운터는 프로세스에 하나라서, 예산을 켜지 않은 다음 World에 마지막 값이 남는다.
        TraceAnimationBudget({});
    }
}

void AnimationBudgetSubsystem::Deinitialize(World& world) noexcept {
    // 등록한 컴포넌트는 World가 Actor를 정리할 때 모두 등록을 풀었다.
    if (world.IsSubsystemTickFunctionRegistered(*this, BudgetTickFunction)) {
        (void)world.UnregisterSubsystemTickFunction(*this, BudgetTickFunction);
    }

    state_.Reset();
    world_ = nullptr;
}

Result<void> AnimationBudgetSubsystem::AddExternalTime(float milliseconds) noexcept {
    if (!IsValidTime(milliseconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    externalMs_ += milliseconds;
    return Result<void>::Success();
}

bool AnimationBudgetSubsystem::IsValidTime(float milliseconds) noexcept {
    return math::IsFinite(milliseconds) && milliseconds >= 0.0f;
}

AnimationBudgetParameters AnimationBudgetSubsystem::CurrentParameters() const noexcept {
    return parameters_ ? parameters_.Value() : ReadAnimationBudgetParameters();
}

void AnimationBudgetSubsystem::SetSignificanceFunction(SignificanceFunction&& function) noexcept {
    if (isCalculating_) {
        // 지금 도는 함수를 없애지 않는다.
        nextSignificance_.Emplace(Move(function));
        return;
    }

    significance_ = Move(function);
}

Result<void> AnimationBudgetSubsystem::Register(BudgetedSkeletalMeshComponent& component) noexcept {
    if (component.budget_ == this) {
        return Result<void>::Success();
    }

    if (state_ == nullptr || !component.HasWorld() || &component.GetWorld() != world_ ||
        !component.IsRegistered()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AnimationBudgetGroups& groups = state_->groups;
    auto slot = groups.Add(component.Handle());
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    if (auto reserved = state_->planner.Reserve(groups.SlotCount()); !reserved) {
        groups.Remove(slot.Value());
        return reserved;
    }

    component.budget_ = this;
    component.budgetSlot_ = slot.Value();
    component.isCostMeasured_ = false;
    component.isPoseRequested_ = false;
    return Result<void>::Success();
}

void AnimationBudgetSubsystem::Unregister(BudgetedSkeletalMeshComponent& component) noexcept {
    if (component.budget_ != this) {
        return;
    }

    state_->groups.Remove(component.budgetSlot_);
    component.budget_ = nullptr;
    component.ReleaseBudgetStep();
    if (!component.isWorkReduced_) {
        return;
    }

    // World가 내려가는 중에는 처리기를 부르지 않는다.
    const WorldState state = world_->State();
    if (state == WorldState::TearingDown || state == WorldState::Destroyed) {
        component.isWorkReduced_ = false;
        return;
    }

    component.NotifyWorkReduction(false);
}

void AnimationBudgetSubsystem::OnTickFunction(World& world, uint8 function,
                                              const TickContext& context) noexcept {
    static_cast<void>(function);
    seconds_ += context.unscaledDeltaSeconds;
    const float spentMs = static_cast<float>(static_cast<double>(spentNanoseconds_) *
                                             MillisecondsPerBudgetNanosecond);
    const float externalMs = externalMs_;
    spentNanoseconds_ = 0;
    externalMs_ = 0.0f;
    if (!isEnabled_ || !IsAnimationBudgetAllowed()) {
        if (isDistributing_) {
            StopDistributing(world);
        }

        return;
    }

    isDistributing_ = true;
    plannedFrame_ = world.Clock().FrameIndex();
    state_->viewers.GatherPlaces(world);
    CalculateSignificance(world);
    // 이 아래부터 SendNotices까지는 게임 코드가 돌지 않는다.
    state_->viewers.GatherViews(world);
    GatherGroups(world);
    AnimationBudgetPlanner::Frame frame;
    frame.parameters = CurrentParameters();
    frame.force = ReadAnimationBudgetForce();
    // 재는 시간도 실제 시간이므로 부드럽게 하는 것도 시간 배율을 따르지 않는다.
    frame.deltaSeconds = static_cast<float>(context.unscaledDeltaSeconds);
    frame.externalMs = externalMs;
    frame.index = context.frameIndex;
    stats_ = state_->planner.Plan(state_->groups.Entries(), frame);
    stats_.spentMs = spentMs;
    TraceAnimationBudget(stats_);
    ApplySteps(world);
    SendNotices(world);
}

void AnimationBudgetSubsystem::StopDistributing(World& world) noexcept {
    isDistributing_ = false;
    stats_ = {};
    TraceAnimationBudget(stats_);
    AnimationBudgetGroups& groups = state_->groups;
    groups.ClearEntries();
    state_->planner.Reset();
    for (uint32 slot = 0; slot < groups.SlotCount(); ++slot) {
        if (!groups.IsUsed(slot)) {
            continue;
        }

        AnimationBudgetSlot& record = groups.Slot(slot);
        (void)world.With<BudgetedSkeletalMeshComponent>(
            record.component, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                component.ReleaseBudgetStep();
                record.hasNotice = component.isWorkReduced_;
                record.wantsReducedWork = false;
            });
    }

    SendNotices(world);
}

void AnimationBudgetSubsystem::CalculateSignificance(World& world) noexcept {
    AnimationBudgetGroups& groups = state_->groups;
    const double maxDistance = AnimationBudgetMaxDistance();
    isCalculating_ = true;
    // 함수가 등록하거나 풀 수 있다. 자리는 옮기지 않으므로 번호로 훑는다.
    for (uint32 slot = 0; slot < groups.SlotCount(); ++slot) {
        if (!groups.IsUsed(slot)) {
            continue;
        }

        const ObjectHandle handle = groups.Slot(slot).component;
        if (world.IsPendingDestroy(handle)) {
            continue;
        }

        (void)world.With<BudgetedSkeletalMeshComponent>(
            handle, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                if (!component.autoCalculateSignificance) {
                    return;
                }

                const float significance =
                    significance_.IsBound()
                        ? significance_.Execute(component)
                        : state_->viewers.SignificanceAt(component.WorldLocation(), maxDistance);
                component.calculatedSignificance_ =
                    math::IsFinite(significance) ? significance : 0.0f;
            });
    }

    isCalculating_ = false;
    if (nextSignificance_) {
        significance_ = Move(nextSignificance_.Value());
        nextSignificance_.Reset();
    }
}

void AnimationBudgetSubsystem::GatherGroups(World& world) noexcept {
    AnimationBudgetGroups& groups = state_->groups;
    groups.BeginGather();
    for (uint32 slot = 0; slot < groups.SlotCount(); ++slot) {
        if (!groups.IsUsed(slot)) {
            continue;
        }

        auto gathered = world.With<BudgetedSkeletalMeshComponent>(
            groups.Slot(slot).component, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                GatherComponent(world, slot, component);
            });
        if (!gathered) {
            groups.Slot(slot).canTick = false;
            groups.Join(slot, AnimationBudgetSlot::None);
        }
    }

    groups.GatherMembers();
}

void AnimationBudgetSubsystem::GatherComponent(World& world, uint32 slot,
                                               BudgetedSkeletalMeshComponent& component) noexcept {
    AnimationBudgetSlot& record = state_->groups.Slot(slot);
    bool isOwnerEnabled = false;
    (void)world.With<Actor>(component.GetOwner(),
                            [&](Actor& owner) noexcept { isOwnerEnabled = owner.IsEnabled(); });
    record.canTick = component.GetState() == ComponentState::Playing && component.IsEnabled() &&
                     component.IsTickEnabled() && isOwnerEnabled &&
                     !world.IsPendingDestroy(component.Handle());

    AnimationBudgetMember& member = record.member;
    member.priority = component.priority_;
    if (component.autoCalculateSignificance) {
        member.priority.significance = component.calculatedSignificance_;
    }

    // 섞기의 입력이 멈추면 몸이 떨린다.
    member.priority.neverSkip |= component.ShouldBlendPhysicsBones();
    member.costMs = component.costMs_;
    member.isMeasured = record.canTick && component.isCostMeasured_;
    member.poseRequested = component.isPoseRequested_;
    member.canReduceWork = component.workReductionChanged.IsBound();
    member.presence = AnimationBudgetPresence::Absent;
    if (record.canTick) {
        if (IsSeen(world, component)) {
            record.seenSeconds = seconds_;
        }

        const bool isOnScreen =
            record.seenSeconds >= 0.0 && seconds_ - record.seenSeconds < BudgetSeenSeconds;
        if (isOnScreen || NeedsPoseOffScreen(component)) {
            member.presence = AnimationBudgetPresence::OnScreen;
        } else if (member.priority.updateOffScreen && member.priority.significance > 0.0f) {
            member.presence = AnimationBudgetPresence::OffScreen;
        }
    }

    state_->groups.Join(slot, RootSlotOf(world, slot, component));
}

uint32
AnimationBudgetSubsystem::RootSlotOf(World& world, uint32 slot,
                                     const BudgetedSkeletalMeshComponent& component) noexcept {
    const ObjectHandle leader = component.LeaderPoseComponent();
    if (leader.IsNull()) {
        return slot;
    }

    uint32 root = AnimationBudgetSlot::None;
    (void)world.With<BudgetedSkeletalMeshComponent>(
        leader, [&](BudgetedSkeletalMeshComponent& found) noexcept {
            root = found.budget_ == this ? found.budgetSlot_ : AnimationBudgetSlot::None;
        });
    return root;
}

bool AnimationBudgetSubsystem::IsSeen(World& world,
                                      const BudgetedSkeletalMeshComponent& component) noexcept {
    const double margin = AnimationBudgetVisibilityMargin();
    const AnimationBudgetViewers& viewers = state_->viewers;
    if (viewers.CanSee(component, margin)) {
        return true;
    }

    if (!component.useOwnerVisibility) {
        return false;
    }

    bool isSeen = false;
    (void)world.With<Actor>(component.GetOwner(), [&](Actor& owner) noexcept {
        for (const ObjectHandle handle : owner.Components()) {
            (void)world.With<PrimitiveComponent>(handle, [&](PrimitiveComponent& part) noexcept {
                isSeen = viewers.CanSee(part, margin);
            });
            if (isSeen) {
                return;
            }
        }
    });
    return isSeen;
}

void AnimationBudgetSubsystem::ApplySteps(World& world) noexcept {
    AnimationBudgetGroups& groups = state_->groups;
    for (uint32 slot = 0; slot < groups.SlotCount(); ++slot) {
        if (!groups.IsUsed(slot)) {
            continue;
        }

        AnimationBudgetSlot& record = groups.Slot(slot);
        const AnimationBudgetEntry* const entry = groups.EntryOf(slot);
        // 매 프레임 계산하는 leader를 따르거나, 묶음을 이끄는 것이 꺼져 있다. 꺼진 것을 이
        // 프레임에 다시 켜면 화면 밖의 것처럼 멈추지 않고 바로 계산한다.
        const bool isReleased = entry == nullptr || !groups.Slot(record.root).canTick;
        (void)world.With<BudgetedSkeletalMeshComponent>(
            record.component, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                if (isReleased) {
                    component.ReleaseBudgetStep();
                } else {
                    component.TakeBudgetStep(entry->isPlanned ? BudgetStepOf(*entry)
                                                              : PoseUpdateStep{},
                                             entry->isPlanned);
                }

                record.wantsReducedWork = entry != nullptr && entry->reducedWork &&
                                          component.workReductionChanged.IsBound();
                record.hasNotice = record.wantsReducedWork != component.isWorkReduced_;
            });
    }
}

void AnimationBudgetSubsystem::SendNotices(World& world) noexcept {
    AnimationBudgetGroups& groups = state_->groups;
    // 처리기가 등록하거나 풀 수 있다. 새로 쓴 자리에는 알릴 것이 없다.
    for (uint32 slot = 0; slot < groups.SlotCount(); ++slot) {
        AnimationBudgetSlot& record = groups.Slot(slot);
        if (!record.hasNotice) {
            continue;
        }

        record.hasNotice = false;
        if (world.IsPendingDestroy(record.component)) {
            continue;
        }

        const bool reduced = record.wantsReducedWork;
        (void)world.With<BudgetedSkeletalMeshComponent>(
            record.component, [&](BudgetedSkeletalMeshComponent& component) noexcept {
                component.NotifyWorkReduction(reduced);
            });
    }
}

} // namespace rocks
