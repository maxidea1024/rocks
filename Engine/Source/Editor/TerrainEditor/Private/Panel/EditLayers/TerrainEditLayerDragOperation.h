#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks {

// edit layer 목록의 줄 하나를 끄는 연산이다(Docs/Design/Terrain 8.11.3절). 같은 지형의 다른 줄이
// 받아 layer의 차례를 바꾼다.
//
// 사용 예:
//   auto drag = SharedPtr<TerrainEditLayerDragOperation>::TryMake(allocator, shaper, terrain,
//   layer); drag.Value()->SetLabel(Text::FromValue(name));
class TerrainEditLayerDragOperation final : public editor::EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(TerrainEditLayerDragOperation, editor::EditorDragOperation)

public:
    TerrainEditLayerDragOperation(SharedPtr<ui::TextShaper> shaper, const Guid& terrainGuid,
                                  const Guid& layer) noexcept
        : EditorDragOperation(Move(shaper)), terrainGuid_(terrainGuid), layer_(layer) {
    }

    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }
    const Guid& Layer() const noexcept {
        return layer_;
    }

private:
    Guid terrainGuid_;
    Guid layer_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
