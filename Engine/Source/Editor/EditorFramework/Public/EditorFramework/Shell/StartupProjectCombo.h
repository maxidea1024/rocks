#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class TextComboBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class StartupProject;
enum class StartupProjectMode : uint8;

// 설정을 mode로 바꾸고, 바꾸지 못하면 notifications(null이면 로그만)에 실패를 알린다. 콤보 고르기와
// Editor Preferences의 되돌리기 화살표가 함께 쓴다. 오류: StartupProject::SetMode의 것.
ROCKS_EDITORFRAMEWORK_API Result<void>
ChangeStartupProject(Allocator& allocator, StartupProject& startup, StartupProjectMode mode,
                     EditorNotifications* notifications) noexcept;

// "Load on Startup" 콤보의 재료다. startup·notifications와 onChanged가 잡은 대상은 콤보보다 오래
// 산다.
struct StartupProjectComboArgs {
    // 보이고 바꿀 설정이다(필수).
    StartupProject* startup = nullptr;
    // 바꾸지 못했을 때 알릴 곳이다(null이면 로그만 남는다).
    EditorNotifications* notifications = nullptr;
    // 0이면 NormalFontSize다.
    float fontSize = 0;
    // 값이 바뀐 뒤 부른다(되돌리기 화살표 다시 보기 등 — 실패해 되돌린 고름에는 부르지 않는다).
    Delegate<void()> onChanged{};
};

// 시작 프로젝트 설정 콤보를 만든다(Docs/Design/RocksStrata 43장 STD262 — 홈 창 맨 아래와 Editor
// Preferences › Loading & Saving › Startup이 함께 쓴다). 항목은 "Home Panel"·"Most Recent
// Project"(번호가 StartupProjectMode 값이다)다. 고르면 바로 저장하고, 저장하지 못하면 앞 값으로
// 되돌리고 알린다. 설정을 바꿀 수 없는 실행이면 꺼진 콤보다. 오류: startup·shaper가 없으면
// InvalidArgument, 콤보 만들기 오류, 할당 실패.
//
// 사용 예:
//   auto combo = MakeStartupProjectCombo(allocator, shaper, {.startup = context.startupProject,
//                                                            .notifications =
//                                                                context.notifications});
ROCKS_EDITORFRAMEWORK_API Result<SharedPtr<ui::TextComboBox>>
MakeStartupProjectCombo(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        StartupProjectComboArgs&& args) noexcept;

} // namespace rocks::editor
