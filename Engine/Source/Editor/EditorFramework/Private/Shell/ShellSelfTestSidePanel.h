#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
struct ShellContent;

// 창 오른쪽의 옆 칸을 보는 셸 self-test다(Docs/Design/RocksStrata 20.13절). 처음 등록된 옆 칸
// 패널을 열어 뷰포트를 덮지 않고 나란히 서는지, 경계를 끌면 폭이 바뀌는지, 탭과 오갈 때 내용이
// 그대로 옮겨 가는지, 닫으면 뷰포트가 자리를 되찾는지 본다. 화면을
// SidePanel.ppm·SidePanelAsTab.ppm에 쓴다. 실패한 검사마다 Error 로그를 남기고 거짓이다. 끝나면 옆
// 칸은 닫혀 있다.
bool RunSidePanelSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                          const ShellContent& content, PanelRegistry& panels) noexcept;

} // namespace rocks::editor
