#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Error.h>
#include <TerrainTools/Patch/TerrainTexturePatchRefusal.h>

namespace rocks {

// 단추 하나를 고른 패치 모두에 한 결과다(RunTerrainPatchAction).
struct TerrainPatchActionOutcome {
    uint32 applied = 0;
    uint32 refused = 0;
    // 처음 거절한 까닭이다. refused가 0이면 None이다.
    TerrainTexturePatchRefusal firstRefusal = TerrainTexturePatchRefusal::None;
    // None이 아니면 실패해 모두 되돌렸다. 까닭은 로그에 있다.
    ErrorCode failure = ErrorCode::None;
    // 실패했는데 되돌리지도 못했다. 일부 패치가 바뀐 채일 수 있다.
    bool isPartlyChanged = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
