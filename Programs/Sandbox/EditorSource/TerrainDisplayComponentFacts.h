#pragma once

#include "MountainLayer.h"

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Object/ObjectHandle.h>

namespace sandbox {

// 편집 표시 장면의 component 하나에 넣은 값이다. 화면이 보여야 할 색을 여기서 계산한다.
struct TerrainDisplayComponentFacts {
    rocks::ObjectHandle component;
    rocks::IntVec2 key;
    // 병합이 배치한 칠 layer 수와, 배치 순서로 놓인 표시 색이다.
    rocks::usize layerCount = 0;
    rocks::LinearColor usageColors[mountain::MountainLayerCount] = {};
    // component 안쪽에 칠한 풀의 weight다(기여 화면의 대상).
    rocks::uint8 grassWeight = 0;
    // 안쪽 정점의 선택 영역 값이다(0이면 영역 없음).
    float region = 0.0f;
    bool selected = false;
    // component 붓이 가리킨다.
    bool pointed = false;
    // 고정한 LOD다(-1이면 고정하지 않는다).
    rocks::int32 forcedLod = -1;
};

} // namespace sandbox
