#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 스크립트 brush의 단이 실패한 곳이다.
enum class TerrainBrushFailureReason : uint8 {
    // 지형의 지금 값을 만들지 못했다.
    Input,
    // render target을 만들지 못했다.
    Target,
    // 스크립트의 함수가 실패했다.
    Script,
    // 그리기, 복사나 읽기가 실패했다.
    Draw,
    // 수가 아니거나 무한한 높이를 냈다.
    Value,
    // 결과를 넣지 못했다.
    Store,
    // 지형의 brush를 읽지 못했다. 단 하나의 실패가 아니라 Failures에는 없다
    // (TerrainEditorBrushes::TerrainError).
    State,
};

// 단 하나의 실패다(TerrainEditorBrushes::Failures).
struct TerrainBrushFailure {
    Guid terrainGuid;
    Guid layer;
    // 실패한 brush다. 어느 것인지 모르면 null이다.
    ObjectHandle brush{};
    TerrainBrushFailureReason reason = TerrainBrushFailureReason::Input;
    ErrorCode error = ErrorCode::None;
};

// 로그에 쓰는 글이다. 예: "its script failed".
constexpr StringView TerrainBrushFailureText(TerrainBrushFailureReason reason) noexcept {
    switch (reason) {
    case TerrainBrushFailureReason::Input:
        return "the terrain under it could not be read";
    case TerrainBrushFailureReason::Target:
        return "its render targets could not be made";
    case TerrainBrushFailureReason::Script:
        return "its script failed";
    case TerrainBrushFailureReason::Draw:
        return "drawing it failed";
    case TerrainBrushFailureReason::Value:
        return "it wrote a height that is not a finite number";
    case TerrainBrushFailureReason::Store:
        return "its result could not be stored";
    case TerrainBrushFailureReason::State:
        return "the script brushes of the terrain could not be read";
    }

    return "it failed";
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
