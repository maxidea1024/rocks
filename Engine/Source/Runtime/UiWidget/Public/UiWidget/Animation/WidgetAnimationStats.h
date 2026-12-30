#pragma once

#include <Base/Types.h>

namespace rocks::ui {

class Application;

// Application 하나의 애니메이션 일괄 평가 통계다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.1절 6항 — 시험·profiler가 읽는다).
struct WidgetAnimationStats {
    // 평가기가 지금 건 프레임 타이머 수다(재생이 있으면 1, 없으면 0).
    uint32 frameTimers = 0;
    // 지금까지 돈 일괄 평가 프레임 수다.
    uint64 batches = 0;
    // 지금까지 평가한 재생 수의 합이다(프레임마다 평가한 재생 수를 더한다).
    uint64 evaluations = 0;
};

// app의 애니메이션 통계다. 평가기가 아직 없으면 모두 0이다.
ROCKS_UIWIDGET_API WidgetAnimationStats AnimationStats(const Application& app) noexcept;

} // namespace rocks::ui
