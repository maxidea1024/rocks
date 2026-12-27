#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class ProjectsWindow;

// 새 프로젝트 창의 self-test다(Docs/Design/RocksStrata 43.4.3절 10). 둘 다 self-test 프로젝트 안의
// 시험 목록만 고치고, 실패한 검사마다 Error 로그를 남긴다. 모두 통과하면 참이다.

// 만들기 모드의 창을 연다(이미 열려 있으면 그 창). 템플릿 하나 이상과 처음 이름, 도구가 없는 실행의
// 오류와 꺼진 Create, 이름 규칙 오류를 보고 NewProjectWindow.ppm을 쓴다. 이어서 열기 모드로 바꾸고
// 되돌아온 뒤 Escape로 닫는다.
bool CheckNewProjectWindow(Allocator& allocator, ui::UiWindowSet& windows,
                           ProjectsWindow& projects) noexcept;

// 가짜 도구로 Create를 누른다. 만드는 동안의 화면(NewProjectBusy.ppm), 만든 뒤 최근 목록과 만든
// 위치, 빌드가 실패한 창(NewProjectFailed.ppm), 취소한 도구가 끝난 뒤 닫히는 창을 본다. 진짜 도구는
// 띄우지 않는다.
bool CheckNewProjectCreate(Allocator& allocator, ui::UiWindowSet& windows,
                           ProjectsWindow& projects) noexcept;

} // namespace rocks::editor
