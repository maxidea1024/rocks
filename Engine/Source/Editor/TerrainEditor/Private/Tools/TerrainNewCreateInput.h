#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainSampleReading.h"
#include "TerrainNewCreateLayer.h"

#include <Core/Containers/Span.h>
#include <TerrainTools/World/TerrainAlphamapType.h>

namespace rocks {

// TerrainNewCreate::Run이 지형에 넣을 내용이다. 모두 빌리며 Run 동안만 쓴다. 비어 있으면 평평하고
// 칠 layer가 없는 지형이다.
struct TerrainNewCreateInput {
    // 다 읽은 오류 없는 결과다. null이면 평평하다.
    const TerrainHeightReading* heights = nullptr;
    // 지형 목록의 차례다. 이름과 (null이 아닌) layer info가 서로 달라야 한다. 아니면
    // CreateTerrain이 거부한다.
    Span<const TerrainNewCreateLayer> layers = {};
    // layers의 weight가 뜻하는 것이다. Layered면 마지막 layer가 맨 위다.
    TerrainAlphamapType alphamapType = TerrainAlphamapType::Additive;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
