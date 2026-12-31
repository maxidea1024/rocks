#include "BakeFollowStep.h"

namespace rocks::bake_session {

namespace BakeFollowStep_cpp {

namespace {

// 취소하지 않은 시도가 있는지다.
bool HasAttempt(const BakeFollowInput& input) noexcept {
    return input.attempt != BakeAttemptState::None && input.attempt != BakeAttemptState::Retiring;
}

// 남은 편집도 후보도 없는 시도다.
BakeFollowStep StepOfAttempt(const BakeFollowInput& input) noexcept {
    if (input.attempt == BakeAttemptState::Failed) {
        return BakeFollowStep::EndWithAttempt;
    }

    const bool isSettled = !input.isFollowing || input.areAssetsCurrent;
    return input.attempt == BakeAttemptState::Computed && isSettled ? BakeFollowStep::AllowBuild
                                                                    : BakeFollowStep::Wait;
}

// 물러나는 worker가 끝난 뒤에 step을 한다. 두 worker가 함께 살아 있지 않게 한다.
BakeFollowStep AfterRetiring(const BakeFollowInput& input, BakeFollowStep step) noexcept {
    return input.attempt == BakeAttemptState::Retiring ? BakeFollowStep::Wait : step;
}

// 따라가지 않는다. 도는 시도로 끝낸다.
BakeFollowStep StepWithoutFollowing(const BakeFollowInput& input) noexcept {
    switch (input.candidate) {
    case BakeCandidateState::Extracting:
        return BakeFollowStep::StopExtract;
    case BakeCandidateState::Ready:
    case BakeCandidateState::Blocked:
        return BakeFollowStep::DropCandidate;
    case BakeCandidateState::None:
    case BakeCandidateState::Stopping:
        break;
    }

    return StepOfAttempt(input);
}

// World가 없어졌고 도는 시도도 없다. 이미 읽은 장면만 구울 수 있다.
BakeFollowStep StepWithoutWorld(const BakeFollowInput& input) noexcept {
    if (input.candidate == BakeCandidateState::Extracting) {
        return BakeFollowStep::StopExtract;
    }

    return AfterRetiring(input, input.candidate == BakeCandidateState::Ready
                                    ? BakeFollowStep::Launch
                                    : BakeFollowStep::EndWithoutWorld);
}

BakeFollowStep StepOfReady(const BakeFollowInput& input) noexcept {
    // 따라가지 않으면 그 뒤에 고친 것은 버린다.
    if (input.isFollowing && input.edits != BakeEditState::None) {
        return BakeFollowStep::DropCandidate;
    }

    if (HasAttempt(input)) {
        return input.isSameScene ? BakeFollowStep::Adopt : BakeFollowStep::Retire;
    }

    return AfterRetiring(input, BakeFollowStep::Launch);
}

} // namespace

} // namespace BakeFollowStep_cpp

BakeFollowStep NextFollowStep(const BakeFollowInput& input) noexcept {
    using namespace BakeFollowStep_cpp;
    if (input.candidate == BakeCandidateState::Stopping) {
        return BakeFollowStep::Wait;
    }

    if (!input.isFollowing && HasAttempt(input)) {
        return StepWithoutFollowing(input);
    }

    if (!input.hasWorld) {
        return StepWithoutWorld(input);
    }

    switch (input.candidate) {
    case BakeCandidateState::Extracting:
        // 섞인 값을 읽지 않게 한다.
        return input.edits != BakeEditState::None ? BakeFollowStep::StopExtract
                                                  : BakeFollowStep::Wait;
    case BakeCandidateState::Ready:
        return StepOfReady(input);
    case BakeCandidateState::Blocked:
        if (!input.isFollowing) {
            return AfterRetiring(input, BakeFollowStep::EndBlocked);
        }

        return input.edits == BakeEditState::Due ? BakeFollowStep::Extract : BakeFollowStep::Wait;
    case BakeCandidateState::None:
    case BakeCandidateState::Stopping:
        break;
    }

    if (input.edits == BakeEditState::Waiting) {
        return BakeFollowStep::Wait;
    }

    // 시도도 후보도 없으면 편집이 없어도 읽는다. 구울 장면이 있어야 한다.
    if (input.edits == BakeEditState::Due || !HasAttempt(input)) {
        return BakeFollowStep::Extract;
    }

    return StepOfAttempt(input);
}

} // namespace rocks::bake_session
