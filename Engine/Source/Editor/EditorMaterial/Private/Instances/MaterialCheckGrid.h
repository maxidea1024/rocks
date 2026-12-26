#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class Element;
class PropertyGrid;
class PropertyGridSource;

} // namespace rocks::ui

namespace rocks::editor {

// self-test가 세부 패널의 줄을 찾는 함수들이다.

// root 아래의 첫 디테일 격자다. 없으면 null이다.
ui::PropertyGrid* FindCheckGrid(ui::Element& root) noexcept;

// parent(맨 위면 0) 아래에서 이름이 name인 줄이나 묶음의 키다. 없으면 0이다.
uint64 FindCheckRow(const ui::PropertyGridSource& source, uint64 parent, StringView name) noexcept;

} // namespace rocks::editor
