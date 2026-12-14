#include <UiCore/FlowDirection.h>

namespace rocks::ui {

namespace {

// UE GSlateEnableLayoutLocalization·현재 culture 판정에 대응하는 프로세스 값이다(UI 스레드 전용).
FlowDirection LocalizedLayoutDirectionValue = FlowDirection::LeftToRight;

} // namespace

FlowDirection GetLocalizedLayoutDirection() noexcept {
    return LocalizedLayoutDirectionValue;
}

void SetLocalizedLayoutDirection(FlowDirection direction) noexcept {
    LocalizedLayoutDirectionValue = direction;
}

} // namespace rocks::ui
