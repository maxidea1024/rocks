#include "FlowDirectionRevision.h"

#include <UiCore/FlowDirection.h>

namespace rocks::ui {

namespace {

// UE GSlateEnableLayoutLocalization·현재 culture 판정에 대응하는 프로세스 값이다(UI 스레드 전용).
FlowDirection LocalizedLayoutDirectionValue = FlowDirection::LeftToRight;

// UE GSlateFlowDirectionShouldFollowCultureByDefault(기본 0)에 대응한다.
bool FollowsCultureByDefaultValue = false;

// cache 없음(0) 다음 값에서 시작한다.
constexpr uint32 FirstFlowDirectionRevision = 1;
uint32 FlowDirectionRevisionValue = FirstFlowDirectionRevision;

} // namespace

FlowDirection GetLocalizedLayoutDirection() noexcept {
    return LocalizedLayoutDirectionValue;
}

void SetLocalizedLayoutDirection(FlowDirection direction) noexcept {
    if (LocalizedLayoutDirectionValue != direction) {
        LocalizedLayoutDirectionValue = direction;
        AdvanceFlowDirectionRevision();
    }
}

bool GetFlowDirectionFollowsCultureByDefault() noexcept {
    return FollowsCultureByDefaultValue;
}

void SetFlowDirectionFollowsCultureByDefault(bool follows) noexcept {
    if (FollowsCultureByDefaultValue != follows) {
        FollowsCultureByDefaultValue = follows;
        AdvanceFlowDirectionRevision();
    }
}

FlowDirection RootFlowDirection() noexcept {
    return FollowsCultureByDefaultValue ? LocalizedLayoutDirectionValue
                                        : FlowDirection::LeftToRight;
}

uint32 CurrentFlowDirectionRevision() noexcept {
    return FlowDirectionRevisionValue;
}

void AdvanceFlowDirectionRevision() noexcept {
    ++FlowDirectionRevisionValue;
    // 한 바퀴 돌면 cache 없음(0)을 건너뛴다.
    if (FlowDirectionRevisionValue == 0) {
        FlowDirectionRevisionValue = FirstFlowDirectionRevision;
    }
}

} // namespace rocks::ui
