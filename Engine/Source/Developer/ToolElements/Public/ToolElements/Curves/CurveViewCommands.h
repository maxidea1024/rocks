#pragma once

#include <ToolElements/Curves/CurveViewCommandIds.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

class CurveView;

// 곡선 화면 명령의 이름·설명·기본 단축키를 set에 더한다(Docs/Design/UiToolkit 53.12.5절 규칙 3).
// 단축키를 사용자가 바꾸게 하는 앱(에디터)이 앱의 명령 셋을 만들 때 한 번 부른다. 오류는
// CommandSet::Add와 같다.
//
// 사용 예(앱이 명령 셋과 단축키를 가질 때):
//   (void)DefineCurveViewCommands(curveCommands);
//   (void)bindings.Register(curveCommands);
//   (void)view->Initialize({.commandSet = &curveCommands, .bindings = &bindings});
//   toolBar.AddCommand(CurveInterpAutoCommand, view->Commands());
ROCKS_TOOLELEMENTS_API Result<void> DefineCurveViewCommands(CommandSet& set) noexcept;

// 명령의 동작을 list에 잇는다. CurveView는 자기 목록(CurveView::Commands)을 스스로 잇는다. 화면
// 밖에 초점이 있을 때도 단축키를 받으려는 앱이 자기 목록에 이을 때만 부른다. view를 부수기 전에
// UnmapCurveViewCommands를 부른다. 오류는 CommandList::Map과 같고, 그때 이은 것은 모두 뗀다.
ROCKS_TOOLELEMENTS_API Result<void> MapCurveViewCommands(CommandList& list,
                                                         CurveView& view) noexcept;
ROCKS_TOOLELEMENTS_API void UnmapCurveViewCommands(CommandList& list) noexcept;

} // namespace rocks::ui
