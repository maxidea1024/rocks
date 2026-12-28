#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class TerrainLayerListView;

namespace ui {

class Element;

} // namespace ui

// Target Layers의 줄 메뉴("Layer Actions")를 만든다(Docs/Design/Terrain 8.10.5절). 메뉴를 연 줄은
// list.MenuTarget()과 MenuLayer()다. 오류: 화면에 붙지 않은 목록이나 모드를 놓은 뒤 NotReady, 할당
// 실패.
Result<SharedPtr<ui::Element>> MakeTerrainLayerMenu(Allocator& allocator,
                                                    TerrainLayerListView& list) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
