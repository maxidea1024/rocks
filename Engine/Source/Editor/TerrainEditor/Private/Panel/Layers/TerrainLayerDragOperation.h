#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>

namespace rocks {

// Target Layers의 줄 하나를 끄는 연산이다(Docs/Design/Terrain 8.10.5절). 같은 지형의 다른 줄이
// 받아 보이는 차례를 바꾼다.
//
// 사용 예:
//   auto drag = SharedPtr<TerrainLayerDragOperation>::TryMake(allocator, shaper, terrain, layer);
//   drag.Value()->SetLabel(Text::FromValue(name));
//   return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
class TerrainLayerDragOperation final : public editor::EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(TerrainLayerDragOperation, editor::EditorDragOperation)

public:
    TerrainLayerDragOperation(SharedPtr<ui::TextShaper> shaper, const Guid& terrainGuid,
                              Name layer) noexcept
        : EditorDragOperation(Move(shaper)), terrainGuid_(terrainGuid), layer_(layer) {
    }

    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }
    Name Layer() const noexcept {
        return layer_;
    }

private:
    Guid terrainGuid_;
    Name layer_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
