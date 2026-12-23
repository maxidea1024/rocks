#pragma once

#include "TerrainEditBlock.h"

#include <Core/Memory/SharedPtr.h>

namespace rocks {

namespace ui {

class Element;
class TextShaper;

} // namespace ui

// 도구를 쓰지 못한 까닭을 창으로 알린다(Docs/Design/Terrain 7.9.4절). 편집기는
// TerrainEditDialogPrompter를, 시험은 부른 수를 세는 것을 쓴다.
class TerrainEditPrompter {
public:
    virtual ~TerrainEditPrompter() = default;

    // from이 붙은 창 위에 보인다. shaper는 셸의 글자 재료다.
    virtual void ShowBlocked(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                             TerrainEditBlock block) noexcept = 0;
};

} // namespace rocks
