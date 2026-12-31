#include "AnimationGraphUnit.h"
#include "AnimationPoseCaptures.h"
#include "AnimationSyncGroups.h"

#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationPoseRecord.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 인스턴스의 수명과 갱신이다(Docs/Design/AnimationGraph 14.4·14.5절).
namespace rocks {

AnimationGraphInstance::AnimationGraphInstance(Allocator& allocator) noexcept
    : allocator_(allocator), units_(allocator), playbacks_(allocator), events_(allocator),
      stateChanges_(allocator), stateWarnings_(allocator), syncWarnings_(allocator),
      clipHits_(allocator), blendHits_(allocator), slotShares_(allocator),
      nextSlotShares_(allocator), inertialRequests_(allocator), buffers_(allocator),
      poseCurves_(allocator), component_(allocator), baseLocal_(allocator), workPose_(allocator),
      baseChannels_(allocator), attributeBlender_(allocator), retiredLayers_(allocator) {
}

AnimationGraphInstance::~AnimationGraphInstance() noexcept = default;

Result<void> AnimationGraphInstance::Initialize(SharedPtr<const AnimationGraphBinding> binding,
                                                uint64 randomSeed, Name path) noexcept {
    ROCKS_ASSERT(binding && !unit_);
    // 컴파일이 막는다. 따로 쿠킹한 에셋이 섞이면 생길 수 있다.
    if (binding->UnitCount() > AnimationMaxGraphUnits) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto unit = UniquePtr<AnimationGraphUnit>::TryMake(allocator_, allocator_, *this);
    if (!unit) {
        return Result<void>::Failure(unit.Error());
    }

    unit_ = Move(unit.Value());
    unit_->SetPath(path);
    if (auto ready = unit_->Initialize(Move(binding), randomSeed); !ready) {
        return ready;
    }

    auto syncGroups = UniquePtr<AnimationSyncGroups>::TryMake(allocator_, allocator_);
    if (!syncGroups) {
        return Result<void>::Failure(syncGroups.Error());
    }

    syncGroups_ = Move(syncGroups.Value());
    if (auto reserved = ReserveUnits(unit_->PlannedTotals()); !reserved) {
        return reserved;
    }

    ListUnits();
    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::SetParameters(Span<const AnimationValueSlot> values) noexcept {
    return unit_->Values().SetParameters(values);
}

bool AnimationGraphInstance::TakeInvalidValue() noexcept {
    bool invalid = false;
    for (AnimationGraphUnit* unit : units_) {
        invalid = unit->Values().TakeInvalid() || invalid;
    }

    return invalid;
}

void AnimationGraphInstance::Reset() noexcept {
    PlaceLayers();
    hasContinuedLayers_ = false;
    for (AnimationGraphUnit* unit : units_) {
        unit->Reset();
    }

    syncGroups_->Reset();
    playbacks_.Clear();
    events_.Clear();
    stateChanges_.Clear();
    stateWarnings_.Clear();
    syncWarnings_.Clear();
    rootMotion_.Reset();
    slotShares_.Clear();
    inertialRequests_.Clear();
    hasCompositionInertia_ = false;
    poseCurves_.Clear();
    // 갱신 번호는 이어서 센다. 재생이 적어 둔 번호와 겹치지 않게 하기 위해서다.
    status_ = Status::NeverUpdated;
    hasSucceeded_ = false;
}

Result<void> AnimationGraphInstance::Update(const AnimationGraphStep& step) noexcept {
    ROCKS_ASSERT(unit_);
    ROCKS_ASSERT(math::IsFinite(step.deltaSeconds) && step.deltaSeconds >= 0.0);
    ROCKS_ASSERT(math::IsFinite(step.worldSeconds));
    ROCKS_ASSERT(math::IsFinite(step.worldDeltaSeconds) && step.worldDeltaSeconds >= 0.0);
    ROCKS_ASSERT(step.lockRoot || !step.extractRootMotion);
    PlaceLayers();
    step_ = step;
    ++update_;
    events_.Clear();
    // 실패한 갱신에서도 상태는 바뀌었을 수 있다. 그 기록을 잃지 않는다.
    if (status_ != Status::UpdateFailed) {
        stateChanges_.Clear();
        stateWarnings_.Clear();
        syncWarnings_.Clear();
    }

    status_ = Status::UpdateFailed;
    playbacks_.Clear();
    nextSlotShares_.Clear();
    nextCompositionInertia_ = false;
    AnimationPoseRecord whole;
    whole.weight = 1.0f;
    whole.rootMotion = 1.0f;
    whole.evaluate = true;
    auto updated = unit_->Update(whole);
    if (updated) {
        updated = Advance();
    }

    // 부르는 쪽의 것이라 갱신이 끝나면 가리키지 않는다.
    step_.events = nullptr;
    step_.compositions = nullptr;
    if (updated) {
        succeeded_ = update_;
        hasSucceeded_ = true;
        status_ = Status::Ready;
        // 앞 배열의 메모리를 다음 갱신에서 다시 쓴다.
        Array<AnimationGraphSlotShare> previous = Move(slotShares_);
        slotShares_ = Move(nextSlotShares_);
        nextSlotShares_ = Move(previous);
        hasCompositionInertia_ = nextCompositionInertia_;
        EndContinuedLayers();
    } else {
        // 앞 갱신의 것이나 모으다 만 것을 읽지 않게 한다.
        events_.Clear();
        rootMotion_.Reset();
        syncGroups_->ForgetPassed(update_);
        // 일부 노드만 알렸을 수 있다. 앞의 것도 아직 끝나지 않았다고 본다.
        hasCompositionInertia_ = hasCompositionInertia_ || nextCompositionInertia_;
    }

    return updated;
}

void AnimationGraphInstance::EndContinuedLayers() noexcept {
    if (!hasContinuedLayers_) {
        return;
    }

    hasContinuedLayers_ = false;
    for (AnimationGraphUnit* unit : units_) {
        unit->EndContinuedLayers();
    }
}

Optional<Transform3f> AnimationGraphInstance::RootMotion() const noexcept {
    if (!rootMotion_.HasRootMotion()) {
        return Optional<Transform3f>();
    }

    // 움직이지 않은 재생의 몫은 움직임 없음이다.
    RootMotionAccumulator motion = rootMotion_;
    motion.MakeUpToFullWeight();
    return Optional<Transform3f>(motion.Transform());
}

Optional<AnimationSyncPoint> AnimationGraphInstance::SyncGroup(Name group) const noexcept {
    ROCKS_ASSERT(unit_);
    return syncGroups_->Find(group, succeeded_);
}

bool AnimationGraphInstance::UsesComponentInertia() const noexcept {
    ROCKS_ASSERT(unit_);
    return unit_->UsesComponentInertia();
}

bool AnimationGraphInstance::UsesInputs() const noexcept {
    return HasNodeWith(&AnimationNodeType::usesInputs);
}

bool AnimationGraphInstance::NeedsEveryBone() const noexcept {
    return HasNodeWith(&AnimationNodeType::needsEveryBone);
}

bool AnimationGraphInstance::ReadsCurves() const noexcept {
    return HasNodeWith(&AnimationNodeType::readsCurves);
}

bool AnimationGraphInstance::HasNodeWith(bool AnimationNodeType::* flag) const noexcept {
    ROCKS_ASSERT(unit_);
    for (const AnimationGraphUnit* unit : units_) {
        for (const RegisteredAnimationNode& node : unit->Binding().Data().program->NodeTypes()) {
            if (node.type.*flag) {
                return true;
            }
        }
    }

    return false;
}

bool AnimationGraphInstance::ShowsSlot(Name slot) const noexcept {
    for (const AnimationGraphUnit* unit : units_) {
        for (const Name shown : unit->Binding().Slots()) {
            if (shown == slot) {
                return true;
            }
        }
    }

    return false;
}

Result<void>
AnimationGraphInstance::AddInertialRequest(const AnimationInertialRequest& request) noexcept {
    for (AnimationInertialRequest& added : inertialRequests_) {
        if (added.boneProfile == request.boneProfile) {
            added.seconds = math::Min(added.seconds, request.seconds);
            added.fromComposition = added.fromComposition || request.fromComposition;
            return Result<void>::Success();
        }
    }

    return inertialRequests_.TryPushBack(request);
}

} // namespace rocks
