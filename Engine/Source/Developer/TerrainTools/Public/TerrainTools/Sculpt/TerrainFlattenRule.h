#pragma once

#include <Base/Types.h>
#include <TerrainTools/Sculpt/TerrainFlattenMode.h>

namespace rocks {

// Flatten의 방식과 계단 값이다(Docs/Design/Terrain 8.9.2절).
struct TerrainFlattenRule {
    TerrainFlattenMode mode = TerrainFlattenMode::Both;
    // 계단 사이의 World 높이(cm)다. Interval과 Terrace가 쓴다.
    float interval = 1.0f;
    // 계단 모서리를 둥글리는 정도다. 작을수록 날카롭다. Terrace가 쓴다.
    float smoothness = 0.0001f;
    // 지형 scale Z와 지형 높이 0의 World Z다. 계단이 World 높이에 맞는다.
    double scaleZ = 100.0;
    double originZ = 0.0;
};

} // namespace rocks
