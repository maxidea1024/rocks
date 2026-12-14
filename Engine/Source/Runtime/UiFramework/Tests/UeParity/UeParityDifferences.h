#pragma once

#include "UeParityTypes.h"

// UE 기준값과 Rocks 결과의 알려진 차이 표다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.6절).
// 의도한 차이와 기능 없음만 둔다. 다른 차이는 Rocks를 고친다. 항목마다 47.6절 표에 같은 줄이 있어야
// 한다.
//
// item은 비교 항목 이름이다: layout.<마디>, records.<단계>, capture.<단계>.<사용자>,
// focus.<단계>.<사용자>. ue·rocks는 비교 실패 로그의 값 조각(UE n·Rocks n)을 이어 붙인 문자열
// 그대로다. 시험은 두 값이 모두 같을 때만 차이로 받고, 쓰이지 않은 항목(Rocks가 UE와 같아졌거나
// 기준값이 바뀜)은 실패로 본다. scene은 장면 이름 또는 "*"(모든 장면)이다. item이 "*"로 끝나면 그
// 앞부분으로 시작하는 항목이다. 같은 원인이 여러 장면에 나오는 차이(창 초점)만 쓴다 — 값 문자열은
// 여전히 정확히 같아야 한다. "*" 장면 항목은 쓰임 검사에서 빠지므로, 같은 원인의 고정 장면 항목
// 하나를 그 앞에 두어 차이가 사라지면 시험이 알게 한다.

namespace rocks::ui::ue_parity {

struct ParityDifference {
    StringView scene;
    StringView item;
    StringView ue;
    StringView rocks;
    // 사유와 문서 근거 절이다.
    StringView reason;
};

// UE SConstraintCanvas는 늘어나는 축의 여백이 공간보다 크거나 점 축의 offset 크기가 음수면 음수
// 크기를 그대로 준다(SConstraintCanvas.cpp 262–281행). Rocks Geometry 크기는 0 이상이 계약이라
// 0에서 자른다. 위치는 같고 그 마디 자신은 둘 다 그리기·hit test가 없다. 자손 배치는 다를 수
// 있다(47.6절).
inline constexpr StringView NegativeCanvasSizeReason =
    "Intended: Rocks geometry size is never negative; canvas child size clamps to 0 (47.6)";

// UE SGridPanel은 공간이 모자란 비중 칸을 음수 폭으로 두고, AlignChild가 그 안의 가운데·끝 정렬
// 자식을 음수 칸 기준으로 놓는다(LayoutUtils.h 656–664행 — 가운데 = 칸 / 2). Rocks는 자식에게 주는
// 칸 크기를 0에서 자른 뒤 정렬한다. 자식 크기는 둘 다 0이다.
inline constexpr StringView NegativeGridCellReason =
    "Intended: Rocks clamps a negative grid cell to 0 before slot alignment (47.6)";

// UE SWrapBox FinalizeLine은 오른쪽→왼쪽에서 세로 Wrap도 x를 세로 한도(높이)로 뒤집는다
// (SWrapBox.cpp 337–340행). 높이로 가로 자리를 뒤집는 것은 UE 결함으로 보고 Rocks는 자기 폭으로
// 뒤집는다(47.3.2절).
inline constexpr StringView VerticalWrapMirrorReason =
    "Intended: UE mirrors vertical wrap x by the height limit; Rocks mirrors by its width (47.3.2)";

// UE는 위젯이 ReleaseMouseCapture를 돌려줄 때까지 capture를 쥔다. Rocks는 풀기를 잊은 요소가
// 입력을 가두지 않게 잡은 버튼의 뗌에서 푼다(PointerReply::capture 계약, 20.12절).
inline constexpr StringView CaptureReleaseReason =
    "Intended: Rocks releases capture on the capturing button's release (20.12)";

// UE SetUserFocus는 활성을 보지 않아 비활성 부모 아래 활성 자식에 초점을 주고 키를 보낸다. Rocks는
// 포인터·그리기처럼 비활성을 물려받아 그 하위 트리에 초점을 주지 않는다(20.5절).
inline constexpr StringView DisabledSubtreeFocusReason =
    "Intended: Rocks gives no focus inside a disabled subtree (20.5)";

// UE는 누름에서 hover를 바꾸지 않고 다음 프레임 합성 이동에서 바꾼다. Rocks는 누름에서도 바꾼다.
// 전처리기가 이동을 삼킨 장면에서만 드러난다(47.3절, 20.12절).
inline constexpr StringView HoverOnPressReason =
    "Intended: Rocks updates hover on a press that came without a move (47.3, 20.12)";

// UE SetUserFocus는 이미 초점을 가진 위젯이면 원인을 바꾸지 않는다(SlateApplication.cpp
// 3026–3032행). Rocks는 외곽선이 마지막 입력을 따르도록 원인을 바꾼다(9장 UW4f1, 20.12절).
inline constexpr StringView SameTargetFocusCauseReason =
    "Intended: Rocks focus cause follows the latest input on the same target (UW4f1, 20.12)";

// UE FSlateUser::ReleaseCapture가 지난 hover 경로를 captor 경로로 덮어쓴다(SlateUser.cpp
// 299–303행). 그래서 capture 중 커서가 captor를 떠났으면 풀린 뒤 첫 이동에서 같은 captor에 나감을
// 또 보내고, captor 위로 돌아왔으면 들어옴 없이 이동만 보낸다. Rocks hover 경로에는 들어옴을 받고
// 나감을 아직 받지 않은 요소만 있다(20.12절).
inline constexpr StringView CaptorDoubleLeaveReason =
    "Intended: Rocks keeps enter and leave paired after a capture ends (20.12)";

// UE SetUserFocus는 잎에서 루트로 올라가 처음 만나는 초점 가능한 위젯에 초점을 준다
// (SlateApplication.cpp 3017–3037행). Rocks는 다른 요소에 조용히 주지 않고 거절한다(20.12절).
inline constexpr StringView NonFocusableTargetReason =
    "Intended: Rocks refuses focus on a non-focusable target instead of an ancestor (20.12)";

// UE는 깨어 있는 프레임마다 합성 이동을 보낸다. Rocks는 hit grid나 그리기 판이 바뀐 때만
// 보낸다(20.14절).
inline constexpr StringView FrameOnlyOnChangeReason =
    "Intended: Rocks synthesizes a pointer move only after the hit grid or paint changed "
    "(20.14)";

// UE는 비활성이 된 위젯이 capture를 그대로 쥔다. Rocks는 비활성 하위 트리를 포인터에서 막아
// capture를 놓는다. 초점은 둘 다 쥔다(20.5절 — UP3b).
inline constexpr StringView DisabledHolderReason =
    "Intended: Rocks releases capture when its holder becomes disabled (20.5)";

// UE 메뉴는 메뉴 내용이 초점을 잃을 때만 닫힌다(MenuStack.cpp 165–171·752–790행). 초점 없이
// 연 메뉴는 바깥을 눌러도 열린 채 남는다. Rocks는 누른 자리로 닫는다(20.15절).
inline constexpr StringView OutsidePressClosesReason =
    "Intended: Rocks closes a menu on an outside press even when the menu never had focus "
    "(20.15)";

// UE MoveFocus는 초점 경로 마디의 형제만 찾아 조상 자신에는 가지 않는다(WidgetPath.cpp 441–474행
// ToNextFocusedPath). 그래서 Tab은 초점 받는 부모 → 자식으로 들어가지만 Shift+Tab은 첫 자식에서 그
// 부모로 돌아가지 못하고 멈춘다. Rocks Tab 순서는 앞 순회이고 Shift+Tab은 그 역순이다(47.6절).
inline constexpr StringView TabPreviousAncestorReason =
    "Intended: Rocks Shift+Tab is the exact reverse of Tab and reaches a focusable ancestor (47.6)";

// UE ToNextFocusedPath는 Next·Previous의 경계 규칙에서 Stop·Wrap만 보고 CustomBoundary는 Escape처럼
// 지나간다(WidgetPath.cpp 451–471행 — 위임은 방향 탐색에서만 부른다). Rocks는 Tab도 경계에서 위임을
// 부른다(UE FNavigationReply::CustomBoundary 설명 "경계에 닿으면 위임을 부른다"대로 —
// NavigationReply.h 83행, 47.6절).
inline constexpr StringView TabCustomBoundaryReason =
    "Intended: Rocks Tab also calls the CustomBoundary delegate at the boundary (47.6)";

// UE는 창 초점(잎이 SWindow)에서 Previous면 MoveFocus가 false라 창에 머문다(WidgetPath.cpp
// 172–181행). Rocks는 Shift+Tab을 Tab의 역으로 두어 마지막 대상으로 간다(20.7절).
inline constexpr StringView WindowFocusShiftTabReason =
    "Intended: Rocks Shift+Tab from window focus goes to the last element (20.7)";

// UE는 요소 초점이 있어도 빈 곳을 누르면 창이 초점을 가져간다. Rocks는 편집 중인 값의 확정을
// 피하려고 요소 초점을 쥐고 외곽선만 끈다(9장 UW4f1, 20.7절).
inline constexpr StringView PressKeepsFocusReason =
    "Intended: Rocks keeps element focus on an empty press (UW4f1, 20.7)";

// UE Custom 위임이 초점 받지 않는 위젯을 돌려주면 ExecuteNavigation이 검사 없이 SetUserFocus를
// 불러 초점이 창으로 떨어진다(SlateApplication.cpp 6534–6548·6646–6650행). Rocks 탐색은 초점 받는
// 대상으로만 옮기고, 아니면 초점을 그대로 둔다(Explicit과 같다 — 20.7절).
inline constexpr StringView NonFocusableNavigationReason =
    "Intended: Rocks navigation never moves focus to a non-focusable target (20.7)";

inline constexpr ParityDifference KnownDifferenceTable[] = {
    {"CanvasStretchShort", "layout.wide", "60 10 -20 10 1", "60 10 0 10 1",
     NegativeCanvasSizeReason},
    {"CanvasStretchShort", "layout.tall", "10 30 10 -10 1", "10 30 10 0 1",
     NegativeCanvasSizeReason},
    {"CanvasStretchShort", "layout.point", "75 5 -10 8 1", "75 5 0 8 1", NegativeCanvasSizeReason},
    {"GridFillShort", "layout.across", "110 0 0 40 1", "120 0 0 40 1", NegativeGridCellReason},
    {"VWrapRightToLeft", "layout.a", "20 0 30 30 1", "170 0 30 30 1", VerticalWrapMirrorReason},
    {"VWrapRightToLeft", "layout.b", "0 0 20 30 1", "150 0 20 30 1", VerticalWrapMirrorReason},
    {"TunnelBubble", "focus.focus.0", "inner Pointer", "inner Direct", SameTargetFocusCauseReason},
    {"TunnelBubble", "focus.keyDown.0", "inner Pointer", "inner Direct",
     SameTargetFocusCauseReason},
    {"TunnelBubble", "focus.keyUp.0", "inner Pointer", "inner Direct", SameTargetFocusCauseReason},
    {"PreviewStops", "focus.focus.0", "inner Pointer", "inner Direct", SameTargetFocusCauseReason},
    {"PreviewStops", "focus.keyDown.0", "inner Pointer", "inner Direct",
     SameTargetFocusCauseReason},
    {"PreviewStops", "focus.keyUp.0", "inner Pointer", "inner Direct", SameTargetFocusCauseReason},
    {"CaptureOutside", "capture.upB.0", "a", "none", CaptureReleaseReason},
    {"CaptureOutside", "capture.moveAfter.0", "a", "none", CaptureReleaseReason},
    {"CaptureOutside", "records.moveAfter", "a:PointerMove/Bubble/Handled",
     "b:PointerEnter/Direct/None, b:PointerMove/Bubble/Handled", CaptureReleaseReason},
    {"CaptureRepress", "capture.upLeft.0", "a", "none", CaptureReleaseReason},
    {"DisabledPath", "records.focusChild", "offChild:FocusReceived/Direct/None", "none",
     DisabledSubtreeFocusReason},
    {"DisabledPath", "records.keyDown",
     "root:KeyDown/Preview/Unhandled, offChild:KeyDown/Preview/Unhandled, "
     "offChild:KeyDown/Bubble/Unhandled, root:KeyDown/Bubble/Unhandled",
     "none", DisabledSubtreeFocusReason},
    {"DisabledPath", "records.keyUp",
     "offChild:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", "none",
     DisabledSubtreeFocusReason},
    {"DisabledPath", "focus.focusChild.0", "offChild Direct", "window Pointer",
     DisabledSubtreeFocusReason},
    {"DisabledPath", "focus.keyDown.0", "offChild Direct", "window Pointer",
     DisabledSubtreeFocusReason},
    {"DisabledPath", "focus.keyUp.0", "offChild Direct", "window Pointer",
     DisabledSubtreeFocusReason},
    {"PreprocessorMove", "records.down",
     "preprocessor:PointerDown/Preview/Unhandled, root:PointerDown/Preview/Unhandled, "
     "a:PointerDown/Preview/Unhandled, a:PointerDown/Bubble/Handled",
     "preprocessor:PointerDown/Preview/Unhandled, a:PointerEnter/Direct/None, "
     "root:PointerEnter/Direct/None, root:PointerDown/Preview/Unhandled, "
     "a:PointerDown/Preview/Unhandled, a:PointerDown/Bubble/Handled",
     HoverOnPressReason},
    {"CaptureReleaseOver", "records.moveAfter",
     "a:PointerLeave/Direct/None, b:PointerEnter/Direct/None, b:PointerMove/Bubble/Handled",
     "b:PointerEnter/Direct/None, b:PointerMove/Bubble/Handled", CaptorDoubleLeaveReason},
    {"FocusNonFocusable", "records.focusLeaf", "root:FocusReceived/Direct/None", "none",
     NonFocusableTargetReason},
    {"FocusNonFocusable", "records.keyDown",
     "root:KeyDown/Preview/Unhandled, root:KeyDown/Bubble/Handled", "none",
     NonFocusableTargetReason},
    {"FocusNonFocusable", "records.keyUp", "root:KeyUp/Bubble/Handled", "none",
     NonFocusableTargetReason},
    {"FocusNonFocusable", "focus.focusLeaf.0", "root Direct", "none None",
     NonFocusableTargetReason},
    {"FocusNonFocusable", "focus.keyDown.0", "root Direct", "none None", NonFocusableTargetReason},
    {"FocusNonFocusable", "focus.keyUp.0", "root Direct", "none None", NonFocusableTargetReason},
    {"FrameUnchanged", "records.frame", "a:PointerMove/Bubble/Handled", "none",
     FrameOnlyOnChangeReason},
    {"FrameDuringCapture", "records.frameAfter",
     "a:PointerLeave/Direct/None, cover:PointerEnter/Direct/None, cover:PointerMove/Bubble/Handled",
     "cover:PointerEnter/Direct/None, cover:PointerMove/Bubble/Handled", CaptorDoubleLeaveReason},
    {"DisableHolder", "records.moveWhile",
     "a:PointerLeave/Direct/None, a:PointerMove/Bubble/Handled",
     "a:PointerLeave/Direct/None, root:PointerMove/Bubble/Handled", DisabledHolderReason},
    {"DisableHolder", "records.up", "a:PointerUp/Bubble/Handled", "root:PointerUp/Bubble/Unhandled",
     DisabledHolderReason},
    {"DisableHolder", "records.frame", "a:PointerMove/Bubble/Handled",
     "a:PointerEnter/Direct/None, a:PointerMove/Bubble/Handled", CaptorDoubleLeaveReason},
    {"DisableHolder", "capture.disable.0", "a", "none", DisabledHolderReason},
    {"DisableHolder", "capture.keyDown.0", "a", "none", DisabledHolderReason},
    {"DisableHolder", "capture.keyUp.0", "a", "none", DisabledHolderReason},
    {"DisableHolder", "capture.moveWhile.0", "a", "none", DisabledHolderReason},
    {"MenuInsidePress", "focus.down.0", "menuContent Direct", "menuContent Pointer",
     SameTargetFocusCauseReason},
    {"MenuInsidePress", "focus.up.0", "menuContent Direct", "menuContent Pointer",
     SameTargetFocusCauseReason},
    {"MenuOpenUnfocused", "menu.down", "menu", "none", OutsidePressClosesReason},
    {"MenuOpenUnfocused", "menu.up", "menu", "none", OutsidePressClosesReason},
    {"TabNested", "records.back3",
     "root:KeyDown/Preview/Unhandled, group:KeyDown/Preview/Unhandled, "
     "x:KeyDown/Preview/Unhandled, x:KeyDown/Bubble/Handled, x:Navigation/Bubble/Escape, "
     "group:Navigation/Bubble/Escape, root:Navigation/Bubble/Escape",
     "root:KeyDown/Preview/Unhandled, group:KeyDown/Preview/Unhandled, "
     "x:KeyDown/Preview/Unhandled, x:KeyDown/Bubble/Handled, x:Navigation/Bubble/Escape, "
     "group:Navigation/Bubble/Escape, root:Navigation/Bubble/Escape, x:FocusLost/Direct/None, "
     "group:FocusReceived/Direct/None",
     TabPreviousAncestorReason},
    {"TabNested", "records.back3Up",
     "x:KeyUp/Bubble/Unhandled, group:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled",
     "group:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", TabPreviousAncestorReason},
    {"TabNested", "records.shiftUp",
     "x:KeyUp/Bubble/Unhandled, group:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled",
     "group:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", TabPreviousAncestorReason},
    {"TabNested", "focus.back3.0", "x Navigation", "group Navigation", TabPreviousAncestorReason},
    {"TabNested", "focus.back3Up.0", "x Navigation", "group Navigation", TabPreviousAncestorReason},
    {"TabNested", "focus.shiftUp.0", "x Navigation", "group Navigation", TabPreviousAncestorReason},
    {"RuleCustomBoundary", "records.tab",
     "root:KeyDown/Preview/Unhandled, group:KeyDown/Preview/Unhandled, "
     "g2:KeyDown/Preview/Unhandled, g2:KeyDown/Bubble/Handled, g2:Navigation/Bubble/Escape, "
     "group:Navigation/Bubble/CustomBoundary, g2:FocusLost/Direct/None, "
     "out:FocusReceived/Direct/None",
     "root:KeyDown/Preview/Unhandled, group:KeyDown/Preview/Unhandled, "
     "g2:KeyDown/Preview/Unhandled, g2:KeyDown/Bubble/Handled, g2:Navigation/Bubble/Escape, "
     "group:Navigation/Bubble/CustomBoundary, g2:FocusLost/Direct/None, "
     "far:FocusReceived/Direct/None",
     TabCustomBoundaryReason},
    {"RuleCustomBoundary", "records.tabUp",
     "out:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled",
     "far:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", TabCustomBoundaryReason},
    {"RuleCustomBoundary", "focus.tab.0", "out Navigation", "far Navigation",
     TabCustomBoundaryReason},
    {"RuleCustomBoundary", "focus.tabUp.0", "out Navigation", "far Navigation",
     TabCustomBoundaryReason},
    {"RuleCustom", "records.toPlain",
     "root:KeyDown/Preview/Unhandled, g1:KeyDown/Preview/Unhandled, g1:KeyDown/Bubble/Handled, "
     "g1:Navigation/Bubble/Custom, g1:FocusLost/Direct/None",
     "root:KeyDown/Preview/Unhandled, g1:KeyDown/Preview/Unhandled, g1:KeyDown/Bubble/Handled, "
     "g1:Navigation/Bubble/Custom",
     NonFocusableNavigationReason},
    {"RuleCustom", "records.toPlainUp", "none",
     "g1:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", NonFocusableNavigationReason},
    {"RuleCustom", "focus.toPlain.0", "window Navigation", "g1 Direct",
     NonFocusableNavigationReason},
    {"RuleCustom", "focus.toPlainUp.0", "window Navigation", "g1 Direct",
     NonFocusableNavigationReason},
    {"WindowFocusShiftTab", "records.back", "none", "b:FocusReceived/Direct/None",
     WindowFocusShiftTabReason},
    {"WindowFocusShiftTab", "records.backUp", "none",
     "b:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", WindowFocusShiftTabReason},
    {"WindowFocusShiftTab", "records.shiftUp", "none",
     "b:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", WindowFocusShiftTabReason},
    {"WindowFocusShiftTab", "focus.back.0", "window Pointer", "b Navigation",
     WindowFocusShiftTabReason},
    {"WindowFocusShiftTab", "focus.backUp.0", "window Pointer", "b Navigation",
     WindowFocusShiftTabReason},
    {"WindowFocusShiftTab", "focus.shiftUp.0", "window Pointer", "b Navigation",
     WindowFocusShiftTabReason},
    {"WindowFocusFromElement", "records.press",
     "root:PointerDown/Preview/Unhandled, root:PointerDown/Bubble/Unhandled, "
     "b:FocusLost/Direct/None",
     "root:PointerDown/Preview/Unhandled, root:PointerDown/Bubble/Unhandled",
     PressKeepsFocusReason},
    {"WindowFocusFromElement", "records.tab", "a:FocusReceived/Direct/None",
     "root:KeyDown/Preview/Unhandled, b:KeyDown/Preview/Unhandled, b:KeyDown/Bubble/Handled, "
     "b:Navigation/Bubble/Escape, root:Navigation/Bubble/Escape",
     PressKeepsFocusReason},
    {"WindowFocusFromElement", "records.tabUp",
     "a:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled",
     "b:KeyUp/Bubble/Unhandled, root:KeyUp/Bubble/Unhandled", PressKeepsFocusReason},
    {"WindowFocusFromElement", "focus.press.0", "window Pointer", "b Pointer",
     PressKeepsFocusReason},
    {"WindowFocusFromElement", "focus.release.0", "window Pointer", "b Pointer",
     PressKeepsFocusReason},
    {"WindowFocusFromElement", "focus.tab.0", "a Navigation", "b Pointer", PressKeepsFocusReason},
    {"WindowFocusFromElement", "focus.tabUp.0", "a Navigation", "b Pointer", PressKeepsFocusReason},
    {"FocusDisabledDirect", "records.focus", "b:FocusReceived/Direct/None", "none",
     DisabledSubtreeFocusReason},
    {"FocusDisabledDirect", "focus.focus.0", "b Direct", "none None", DisabledSubtreeFocusReason},
};

inline constexpr Span<const ParityDifference> KnownDifferences{KnownDifferenceTable};

} // namespace rocks::ui::ue_parity
