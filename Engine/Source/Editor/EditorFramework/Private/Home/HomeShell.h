#pragma once

#include <Base/Types.h>

namespace rocks::ui {

class FontText;
class UiRenderer;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
struct EditorShellArgs;

// 홈 창을 띄우고 닫힐 때까지 돌린다(Docs/Design/RocksStrata 43.4.1절 1·2 — UE 홈 화면 창). 셸은
// 글꼴을 세운 뒤 프로젝트 없는 사람 실행이나 `--self-test --home-test`일 때 RunWindows 대신 이것을
// 부른다. 에셋·레벨·Tryout·패널·메뉴 등록부를 만들지 않는다. 창 하나(홈 View)와 Project Browser
// 창(owner 홈 창), 최근 목록, 프로젝트 바꾸기(저장 물음 없음)만 쓴다.
//
// self-test면 self-test 프로젝트를 준비하고 그 안 최근 목록 폴더에 시험 목록을 만든 뒤 홈
// self-test를 돌린다(43.4.1절 8). 돌려주는 값은 ShellExit 종료 코드다.
//
// 수명: renderer·font·notifications는 이 호출보다 오래 산다. UI 스레드에서만 부른다.
int32 RunHome(const EditorShellArgs& args, ui::UiRenderer& renderer, ui::FontText& font,
              EditorNotifications& notifications) noexcept;

} // namespace rocks::editor
