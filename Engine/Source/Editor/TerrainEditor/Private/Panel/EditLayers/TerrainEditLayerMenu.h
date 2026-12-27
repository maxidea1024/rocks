#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class TerrainEditLayerListView;

namespace ui {

class Element;

} // namespace ui

// Edit Layers의 줄 메뉴를 만든다(Docs/Design/Terrain 8.11.3절). 메뉴를 연 줄은 list.MenuLayer()다.
// 할 수 없는 항목은 꺼지고 툴팁이 까닭이다. 오류: 화면에 붙지 않은 목록, 모드를 놓은 뒤나 layer가
// 사라진 뒤 NotReady, 할당 실패.
Result<SharedPtr<ui::Element>> MakeTerrainEditLayerMenu(Allocator& allocator,
                                                        TerrainEditLayerListView& list) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
