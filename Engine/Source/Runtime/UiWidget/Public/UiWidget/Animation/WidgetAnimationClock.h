#pragma once

#include <Meta/Annotations.h>
#include <UiCore/UiClock.h>

namespace rocks::ui {

// 애니메이션이 시간을 재는 시계다(Docs/Design/UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md
// 53.6.1절 4항 — 리플렉션 enum, 저장은 enumerator 이름). 뜻은 UiCore UiClock과 같다(UiCore는
// 리플렉션 모듈이 아니라 저장용 enum을 따로 둔다). 기본 Real은 UE UMG와 같은 실제 시간이다.
ROCKS_ENUM(ScriptType)
enum class WidgetAnimationClock : uint8 {
    Real,
    Game,
    GameUndilated,
    Cutscene
};

// 같은 이름의 UiClock이다.
constexpr UiClock ToUiClock(WidgetAnimationClock clock) noexcept {
    return static_cast<UiClock>(clock);
}

static_assert(static_cast<uint8>(WidgetAnimationClock::Cutscene) + 1 == UiClockCount,
              "WidgetAnimationClock must follow UiClock");

} // namespace rocks::ui
