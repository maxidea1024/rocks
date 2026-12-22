#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeActiveStates.h>

// 활성 상태 경로다(UE FStateTreeActiveStates — Docs/Design/StateTree 4.3·10.9절).
namespace rocks {

const StateTreeActiveState& StateTreeActiveStates::operator[](uint32 index) const noexcept {
    if (index >= num_) {
        platform::Fatal("StateTreeActiveStates index is out of range");
    }

    return states_[index];
}

const StateTreeActiveState& StateTreeActiveStates::Last() const noexcept {
    if (num_ == 0) {
        platform::Fatal("StateTreeActiveStates::Last on an empty path");
    }

    return states_[num_ - 1];
}

bool StateTreeActiveStates::Contains(uint32 id) const noexcept {
    return IndexOfReverse(id) != num_;
}

uint32 StateTreeActiveStates::IndexOfReverse(uint32 id) const noexcept {
    for (uint32 index = num_; index != 0; --index) {
        if (states_[index - 1].id == id) {
            return index - 1;
        }
    }

    return num_;
}

uint32 StateTreeActiveStates::IndexOf(StateTreeStateHandle state, uint32 tree) const noexcept {
    if (!state.IsValid()) {
        return num_;
    }

    for (uint32 index = num_; index != 0; --index) {
        if (states_[index - 1].state == state && TreeOf(index - 1) == tree) {
            return index - 1;
        }
    }

    return num_;
}

uint32 StateTreeActiveStates::IdOf(StateTreeStateHandle state, uint32 tree) const noexcept {
    const uint32 index = IndexOf(state, tree);
    return index != num_ ? states_[index].id : 0;
}

bool StateTreeActiveStates::Push(StateTreeActiveState state) noexcept {
    if (frameCount_ == 0) {
        platform::Fatal("StateTreeActiveStates::Push without a frame");
    }

    if (num_ == StateTreeMaxActivePathStates ||
        num_ - frames_[frameCount_ - 1].statesBegin == StateTreeMaxActiveStates) {
        return false;
    }

    states_[num_] = state;
    ++num_;
    return true;
}

void StateTreeActiveStates::Pop() noexcept {
    if (num_ == 0) {
        platform::Fatal("StateTreeActiveStates::Pop on an empty path");
    }

    --num_;
    if (frames_[frameCount_ - 1].statesBegin == num_) {
        --frameCount_;
    }
}

bool StateTreeActiveStates::PushFrame(StateTreeStateHandle rootState, uint32 tree) noexcept {
    if (frameCount_ == StateTreeMaxActiveFrames) {
        return false;
    }

    frames_[frameCount_] = StateTreeActiveFrame{rootState, static_cast<uint16>(num_), tree};
    ++frameCount_;
    return true;
}

void StateTreeActiveStates::Truncate(uint32 stateCount, uint32 frameCount) noexcept {
    if (stateCount > num_ || frameCount > frameCount_ ||
        (frameCount != 0 && frames_[frameCount - 1].statesBegin > stateCount)) {
        platform::Fatal("StateTreeActiveStates::Truncate past the end");
    }

    num_ = stateCount;
    frameCount_ = frameCount;
}

void StateTreeActiveStates::KeepFrames(uint32 frameCount) noexcept {
    if (frameCount > frameCount_) {
        platform::Fatal("StateTreeActiveStates::KeepFrames past the end");
    }

    if (frameCount != frameCount_) {
        num_ = frames_[frameCount].statesBegin;
        frameCount_ = frameCount;
    }
}

uint32 StateTreeActiveStates::FrameOf(uint32 index) const noexcept {
    if (index >= num_) {
        platform::Fatal("StateTreeActiveStates::FrameOf index is out of range");
    }

    uint32 frame = frameCount_ - 1;
    while (frames_[frame].statesBegin > index) {
        --frame;
    }

    return frame;
}

bool StateTreeActiveStates::IsTreeRoot(uint32 frame) const noexcept {
    if (frame >= frameCount_) {
        platform::Fatal("StateTreeActiveStates::IsTreeRoot frame is out of range");
    }

    return frame == 0 || frames_[frame - 1].tree != frames_[frame].tree;
}

bool StateTreeActiveStates::BeginsTree(uint32 index) const noexcept {
    const uint32 frame = FrameOf(index);
    return frames_[frame].statesBegin == index && IsTreeRoot(frame);
}

uint32 StateTreeActiveStates::FirstFrameOf(uint32 tree) const noexcept {
    uint32 frame = 0;
    while (frame < frameCount_ && frames_[frame].tree != tree) {
        ++frame;
    }

    return frame;
}

} // namespace rocks
