#pragma once

#include <Core/Memory/Allocator.h>
#include <Base/Types.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class HomeView;
class ProjectsWindow;
class RecentProjects;
class ShellProjectSwitch;
class StartupProject;

// 홈 창 self-test다(Docs/Design/RocksStrata 43.4.1절 8 — `--self-test --home-test`). 창이 홈 창
// 하나인지, 제목, 타일 둘(첫째 있음·"Current"·처음 고름, 둘째 없음·"?"), New Project가 만들기 창을
// 엶, 열기가 프로세스를 띄우지 않음(CanSwitch 거짓), My Projects가 Project Browser 창을 열고
// Escape가 닫음, Remove from List 뒤 타일 하나·빈 목록 문구를 본다. 캡처 HomeWindow.ppm(타일 둘)과
// HomeWindowEmpty.ppm(빈 목록)을 쓴다. "Load on Startup" 콤보는 고르면 startup 값을 바꾼다(메모리만
// — startup은 파일에 붙지 않은 객체다). 실패한 검사마다 Error 로그를 남기고 ShellExit 종료 코드를
// 돌려준다. recent는 시험 목록을 담은 저장소다(Remove from List가 저장한다).
int32 RunHomeSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& home,
                      HomeView& view, ProjectsWindow& projectsWindow, RecentProjects& recent,
                      const ShellProjectSwitch& projects, StartupProject& startup) noexcept;

} // namespace rocks::editor
