#pragma once

#include <Base/Guid.h>

// 곡선 화면 명령의 번호다(Docs/Design/UiToolkit 53.12.5절 — UE FCurveEditorCommands). 정의는
// DefineCurveViewCommands, 동작은 MapCurveViewCommands가 넣는다.
namespace rocks::ui {

// 명령 id 영역이다(GUID 앞 절반, "TOOLCURV"). 사용자 단축키 파일이 id로 가리키므로 번호를 바꾸지
// 않는다.
inline constexpr uint64 CurveViewCommandDomain = 0x544F4F4C43555256ull;

inline constexpr Guid CurveFitCommand{CurveViewCommandDomain, 1};
inline constexpr Guid CurveFitTimeCommand{CurveViewCommandDomain, 2};
inline constexpr Guid CurveFitValueCommand{CurveViewCommandDomain, 3};
inline constexpr Guid CurveSelectAllCommand{CurveViewCommandDomain, 4};
inline constexpr Guid CurveDeselectAllCommand{CurveViewCommandDomain, 5};
inline constexpr Guid CurveDeleteKeysCommand{CurveViewCommandDomain, 6};
inline constexpr Guid CurveAddKeysCommand{CurveViewCommandDomain, 7};
inline constexpr Guid CurveNudgeLeftCommand{CurveViewCommandDomain, 8};
inline constexpr Guid CurveNudgeRightCommand{CurveViewCommandDomain, 9};
inline constexpr Guid CurveInterpAutoCommand{CurveViewCommandDomain, 10};
inline constexpr Guid CurveInterpUserCommand{CurveViewCommandDomain, 11};
inline constexpr Guid CurveInterpBreakCommand{CurveViewCommandDomain, 12};
inline constexpr Guid CurveInterpLinearCommand{CurveViewCommandDomain, 13};
inline constexpr Guid CurveInterpConstantCommand{CurveViewCommandDomain, 14};
inline constexpr Guid CurveWeightedCommand{CurveViewCommandDomain, 15};
inline constexpr Guid CurveFlattenCommand{CurveViewCommandDomain, 16};
inline constexpr Guid CurveStraightenCommand{CurveViewCommandDomain, 17};
inline constexpr Guid CurveExtrapolateBeforeCycleCommand{CurveViewCommandDomain, 18};
inline constexpr Guid CurveExtrapolateBeforeCycleWithOffsetCommand{CurveViewCommandDomain, 19};
inline constexpr Guid CurveExtrapolateBeforeOscillateCommand{CurveViewCommandDomain, 20};
inline constexpr Guid CurveExtrapolateBeforeLinearCommand{CurveViewCommandDomain, 21};
inline constexpr Guid CurveExtrapolateBeforeConstantCommand{CurveViewCommandDomain, 22};
inline constexpr Guid CurveExtrapolateAfterCycleCommand{CurveViewCommandDomain, 23};
inline constexpr Guid CurveExtrapolateAfterCycleWithOffsetCommand{CurveViewCommandDomain, 24};
inline constexpr Guid CurveExtrapolateAfterOscillateCommand{CurveViewCommandDomain, 25};
inline constexpr Guid CurveExtrapolateAfterLinearCommand{CurveViewCommandDomain, 26};
inline constexpr Guid CurveExtrapolateAfterConstantCommand{CurveViewCommandDomain, 27};
inline constexpr Guid CurveTangentsAllCommand{CurveViewCommandDomain, 28};
inline constexpr Guid CurveTangentsUserCommand{CurveViewCommandDomain, 29};
inline constexpr Guid CurveTangentsSelectedCommand{CurveViewCommandDomain, 30};
inline constexpr Guid CurveTangentsNoneCommand{CurveViewCommandDomain, 31};
inline constexpr Guid CurveViewAbsoluteCommand{CurveViewCommandDomain, 32};
inline constexpr Guid CurveViewNormalizedCommand{CurveViewCommandDomain, 33};
inline constexpr Guid CurveViewStackedCommand{CurveViewCommandDomain, 34};

} // namespace rocks::ui
