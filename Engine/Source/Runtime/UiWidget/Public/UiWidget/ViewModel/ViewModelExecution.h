#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 결합 실행 시점이다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.2절 2·8항 —
// UE EMVVMExecutionMode, 값 순서도 같다). Immediate는 소스 통지 안에서 바로, Delayed는 통지된
// 결합을 그 프레임 배치 전에 한 번, Tick은 통지와 무관하게 매 프레임 배치 전에 실행한다. Auto는
// 결합이 통지 필드 둘 이상을 구독하면 Delayed, 아니면 Immediate다(UE DelayedWhenSharedElseImmediate
// — 기본값). Construct·소스 교체 때의 첫 실행은 실행 시점과 무관하게 바로 한다. 지연·매 프레임
// 실행은 UserWidget이 트리에 붙어 있을 때만 돈다(붙지 않은 동안은 WidgetViewModels::FlushDelayed).
ROCKS_ENUM(ScriptType)
enum class ViewModelExecution : uint8 {
    Immediate = 0,
    Delayed = 1,
    Tick = 2,
    Auto = 3,
};

} // namespace rocks::ui
