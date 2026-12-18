#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 애니메이션 사건 결합의 사건이다(UE EWidgetAnimationEvent —
// Docs/Design/UiToolkit/53-Ut6Completion/ 53.06-Uh2Design.ko.md 53.6.1절 5항). Started는 첫 평가
// 뒤, Finished는 끝(Finished·Stopped) 뒤다. 해체 취소와 실패 끝은 Finished를 부르지 않는다.
ROCKS_ENUM(ScriptType)
enum class WidgetAnimationEvent : uint8 {
    Started,
    Finished
};

} // namespace rocks::ui
