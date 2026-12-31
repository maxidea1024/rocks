#pragma once

#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Application;

} // namespace rocks::ui

namespace rocks::editor {

class ShellExtensions;

// 커서 밑의 요소(없으면 초점 요소)의 이름과 툴팁, 그것을 품은 것들의 이름을 모아 도움말 확장에
// 묻는다(Docs/Design/RocksStrata 20.13절 9). 읽을 것이 없으면 아무것도 하지 않는다. 오류: 할당
// 실패.
Result<void> ExplainHoveredElement(ui::Application& app, const Text& windowTitle,
                                   ShellExtensions& extensions, Allocator& allocator) noexcept;

} // namespace rocks::editor
