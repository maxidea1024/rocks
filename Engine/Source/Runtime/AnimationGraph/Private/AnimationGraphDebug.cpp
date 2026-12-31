#include "AnimationActiveTransition.h"
#include "AnimationGraphUnit.h"
#include "AnimationPoseCaptures.h"
#include "AnimationStateMachine.h"
#include "Nodes/StateMachineAnimationNode.h"

#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집기가 도는 그래프를 바꾸는 부분이다(Docs/Design/AnimationGraph 21.7.4절).
namespace rocks {

void AnimationGraphUnit::ForceState(uint32 machine, uint32 state, uint64 update) noexcept {
    MachineState(Program().Machines()[machine]).ForceState(state, update);
}

Result<bool>
AnimationGraphInstance::DebugCapturePoses(Span<const AnimationPoseCaptureKey> keys) noexcept {
    if (keys.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    if (!captures_) {
        auto made = UniquePtr<AnimationPoseCaptures>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        captures_ = Move(made.Value());
    }

    return captures_->Ask(keys);
}

const AnimationCapturedPose*
AnimationGraphInstance::DebugCapturedPose(const AnimationPoseCaptureKey& key) const noexcept {
    return captures_ ? captures_->Find(key) : nullptr;
}

Result<void> AnimationGraphInstance::DebugSetState(Name machine, Name state) noexcept {
    ROCKS_ASSERT(unit_);
    for (AnimationGraphUnit* const unit : units_) {
        const Optional<uint32> index = unit->FindMachinePath(machine);
        if (!index) {
            continue;
        }

        const auto found = unit->FindState(Name(), state, *index);
        if (!found || state.IsNone()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const AnimationPoseRecord& record = unit->Record(unit->Program().Machines()[*index].pose);
        if (status_ != Status::Ready || record.updated != succeeded_) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        unit->ForceState(*index, found->state, update_ + 1);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> AnimationGraphInstance::DebugSetPlaybackPosition(Name graph,
                                                              const ContentHash& program,
                                                              uint32 node,
                                                              double seconds) noexcept {
    ROCKS_ASSERT(unit_);
    if (!math::IsFinite(seconds)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AnimationGraphUnit* const unit = FindUnit(graph);
    if (unit == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 다른 프로그램에서는 번호의 뜻이 다르다.
    if (!(unit->Binding().Data().programHash == program)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (node >= unit->Program().Poses().Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (status_ != Status::Ready || unit->Record(node).updated != succeeded_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AnimationClipPlayback* largest = nullptr;
    for (const AnimationPlaybackRecord& playback : playbacks_) {
        if (playback.unit != unit || playback.node != node || playback.clip == nullptr ||
            playback.clip->sample_) {
            continue;
        }

        if (largest == nullptr || playback.clip->weight_ > largest->weight_) {
            largest = playback.clip;
        }
    }

    if (largest == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 옮겨도 다음 갱신에 컴포지션의 자리로 돌아간다.
    const AnimationSyncRecord& sync = largest->sync_;
    if (sync.update == succeeded_ && sync.followsComposition) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    largest->MoveTo(seconds, update_ + 1);
    return Result<void>::Success();
}

} // namespace rocks

#endif
