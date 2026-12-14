#pragma once

#include "UeParityTypes.h"

// UE 기준값과 Rocks 결과의 알려진 차이 표다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.6절).
// 의도한 차이와 기능 없음만 둔다. 다른 차이는 Rocks를 고친다. 항목마다 47.6절 표에 같은 줄이 있어야
// 한다.
//
// item은 비교 항목 이름이다: layout.<마디>, records.<단계>, capture.<단계>.<사용자>,
// focus.<단계>.<사용자>. ue·rocks는 비교 실패 로그에 나오는 값 문자열 그대로다. 시험은 두 값이 모두
// 같을 때만 차이로 받고, 쓰이지 않은 항목(Rocks가 UE와 같아졌거나 기준값이 바뀜)은 실패로 본다.

namespace rocks::ui::ue_parity {

struct ParityDifference {
    StringView scene;
    StringView item;
    StringView ue;
    StringView rocks;
    // 사유와 문서 근거 절이다.
    StringView reason;
};

// UE는 처리되지 않은 누름에서 초점 받을 마디가 없으면 SWindow에 초점을 준다(SlateApplication.cpp
// 5485–5503행). Rocks에는 창 Element가 없어 초점이 없다. 창 초점에서의 Tab 동작은 UP3에서 정한다.
inline constexpr StringView WindowFocusReason =
    "Missing feature: Rocks has no window focus; Tab behavior decided in UP3 (47.3)";

inline constexpr ParityDifference KnownDifferenceTable[] = {
    {"PointerDownUp", "focus.downB.0", "window Pointer", "none None", WindowFocusReason},
    {"PointerDownUp", "focus.upB.0", "window Pointer", "none None", WindowFocusReason},
    {"PointerDownUp", "focus.moveA.0", "window Pointer", "none None", WindowFocusReason},
    {"PointerDownUp", "focus.downA.0", "window Pointer", "none None", WindowFocusReason},
    {"PointerDownUp", "focus.upA.0", "window Pointer", "none None", WindowFocusReason},
};

inline constexpr Span<const ParityDifference> KnownDifferences{KnownDifferenceTable};

} // namespace rocks::ui::ue_parity
