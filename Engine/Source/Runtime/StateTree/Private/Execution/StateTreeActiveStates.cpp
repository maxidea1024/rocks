#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeActiveStates.h>

// 활성 상태 경로다(UE FStateTreeActiveStates — Docs/Design/StateTree 4.3절).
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

uint32 StateTreeActiveStates::IdOfReverse(StateTreeStateHandle state) const noexcept {
    if (!state.IsValid()) {
        return 0;
    }

    for (uint32 index = num_; index != 0; --index) {
        if (states_[index - 1].state == state) {
            return states_[index - 1].id;
        }
    }

    return 0;
}

bool StateTreeActiveStates::Push(StateTreeActiveState state) noexcept {
    if (num_ == StateTreeMaxActiveStates) {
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
}

void StateTreeActiveStates::Truncate(uint32 count) noexcept {
    if (count > num_) {
        platform::Fatal("StateTreeActiveStates::Truncate past the end");
    }

    num_ = count;
}

} // namespace rocks
