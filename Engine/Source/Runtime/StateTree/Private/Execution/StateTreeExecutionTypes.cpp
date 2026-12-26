#include <StateTree/Execution/StateTreeExecutionTypes.h>

namespace rocks {

namespace {

// run status의 우선순위다(UE GetPriorityRunStatus PriorityMatrix — 값 번호 순: Running, Stopped,
// Succeeded, Failed, Unset).
constexpr uint8 StateTreeRunStatusPriority[] = {1, 2, 3, 4, 0};

static_assert(static_cast<uint8>(StateTreeRunStatus::Running) == 0);
static_assert(static_cast<uint8>(StateTreeRunStatus::Unset) == 4);
static_assert(static_cast<uint8>(StateTreeRunStatus::Succeeded) ==
              static_cast<uint8>(StateTreeTaskStatus::Succeeded));
static_assert(static_cast<uint8>(StateTreeRunStatus::Failed) ==
              static_cast<uint8>(StateTreeTaskStatus::Failed));
static_assert(static_cast<uint8>(StateTreeRunStatus::Stopped) ==
              static_cast<uint8>(StateTreeTaskStatus::Stopped));

} // namespace

StringView StateTreeRunStatusName(StateTreeRunStatus status) noexcept {
    switch (status) {
    case StateTreeRunStatus::Running:
        return "Running";
    case StateTreeRunStatus::Stopped:
        return "Stopped";
    case StateTreeRunStatus::Succeeded:
        return "Succeeded";
    case StateTreeRunStatus::Failed:
        return "Failed";
    default:
        return "Unset";
    }
}

StateTreeRunStatus StateTreePriorityRunStatus(StateTreeRunStatus a, StateTreeRunStatus b) noexcept {
    return StateTreeRunStatusPriority[static_cast<uint8>(a)] >
                   StateTreeRunStatusPriority[static_cast<uint8>(b)]
               ? a
               : b;
}

StateTreeTaskStatus StateTreeToTaskStatus(StateTreeRunStatus status) noexcept {
    return status == StateTreeRunStatus::Unset ? StateTreeTaskStatus::Running
                                               : static_cast<StateTreeTaskStatus>(status);
}

StateTreeRunStatus StateTreeToRunStatus(StateTreeTaskStatus status) noexcept {
    return static_cast<StateTreeRunStatus>(status);
}

StateTreeStateHandle StateTreeCompletionHandle(StateTreeRunStatus status) noexcept {
    switch (status) {
    case StateTreeRunStatus::Succeeded:
        return StateTreeStateHandle::Succeeded();
    case StateTreeRunStatus::Failed:
        return StateTreeStateHandle::Failed();
    default:
        return StateTreeStateHandle::Stopped();
    }
}

StateTreeRunStatus StateTreeCompletionStatusOf(StateTreeStateHandle state) noexcept {
    if (state == StateTreeStateHandle::Succeeded()) {
        return StateTreeRunStatus::Succeeded;
    }

    if (state == StateTreeStateHandle::Failed()) {
        return StateTreeRunStatus::Failed;
    }

    if (state == StateTreeStateHandle::Stopped()) {
        return StateTreeRunStatus::Stopped;
    }

    return StateTreeRunStatus::Unset;
}

} // namespace rocks
