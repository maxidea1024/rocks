#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainScriptBrushState.h"

#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainBrushFailure.h>

namespace rocks {

// 스크립트 brush 목록의 한 줄이다(Docs/Design/Terrain 18.10.2절).
struct TerrainScriptBrushEntry {
    ObjectHandle brush{};
    // 화면에 보이는 이름이다. Actor의 label이고, 비었으면 타입의 이름이다.
    String label{TerrainAllocator()};
    bool isVisible = true;
    bool affectsHeight = false;
    bool affectsWeights = false;
    bool affectsVisibility = false;
    TerrainScriptBrushState state = TerrainScriptBrushState::None;
    // state가 Failed일 때의 까닭이다.
    TerrainBrushFailureReason reason = TerrainBrushFailureReason::Input;

    // target을 바꾸는 brush인지다.
    bool Affects(TerrainBrushTarget target) const noexcept {
        switch (target) {
        case TerrainBrushTarget::Height:
            return affectsHeight;
        case TerrainBrushTarget::Weight:
            return affectsWeights;
        case TerrainBrushTarget::Visibility:
            break;
        }

        return affectsVisibility;
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
