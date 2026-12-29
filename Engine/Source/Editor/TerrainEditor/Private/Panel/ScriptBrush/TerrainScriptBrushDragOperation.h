#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/DragDrop/EditorDragOperation.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 스크립트 brush 목록의 줄 하나를 끄는 연산이다(Docs/Design/Terrain 18.10.2절). 같은 목록의 다른
// 줄이 받아 차례를 바꾸고, edit layer 목록의 줄이 받아 그 layer로 옮긴다.
//
// 사용 예:
//   auto drag = SharedPtr<TerrainScriptBrushDragOperation>::TryMake(allocator, shaper, terrain,
//                                                                   layer, brush);
//   drag.Value()->SetLabel(Text::FromValue(name));
class TerrainScriptBrushDragOperation final : public editor::EditorDragOperation {
    ROCKS_UI_DRAG_OPERATION(TerrainScriptBrushDragOperation, editor::EditorDragOperation)

public:
    // layer는 brush가 지금 있는 edit layer다.
    TerrainScriptBrushDragOperation(SharedPtr<ui::TextShaper> shaper, const Guid& terrainGuid,
                                    const Guid& layer, ObjectHandle brush) noexcept
        : EditorDragOperation(Move(shaper)), terrainGuid_(terrainGuid), layer_(layer),
          brush_(brush) {
    }

    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }
    const Guid& Layer() const noexcept {
        return layer_;
    }
    ObjectHandle Brush() const noexcept {
        return brush_;
    }

private:
    Guid terrainGuid_;
    Guid layer_;
    ObjectHandle brush_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
