#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

class PanelRegistry;
class ShellLayout;
struct ShellContent;

// 좌우 사이드바에 접은 패널을 보는 셸 self-test다(Docs/Design/RocksStrata 44.4.4절). 뷰포트가 아닌
// 열린 패널 둘을 접고(뷰포트가 넓어진다), 단추로 서랍을 열고, 고정 단추로 고정하고 풀고, 밖을 눌러
// 접는다. 화면을 SidebarFolded.ppm·SidebarDrawer.ppm·SidebarPinned.ppm에 쓴다. 실패한 검사마다
// Error 로그를 남기고 거짓이다. 끝나면 기본 배치로 돌아간다.
bool RunSidebarSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ui::UiWindow& primary,
                        const ShellContent& content, PanelRegistry& panels,
                        ShellLayout& layout) noexcept;

} // namespace rocks::editor
