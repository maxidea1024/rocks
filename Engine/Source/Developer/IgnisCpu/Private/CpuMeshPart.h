#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

#include "EmbreeHandle.h"

namespace rocks::ignis {

inline constexpr uint32 NoCpuMeshPart = NumericLimits<uint32>::Max();
inline constexpr uint32 NoFlattenedInstance = NumericLimits<uint32>::Max();

// 따로 만드는 메시 BVH 하나다.
struct CpuMeshPart {
    // BakeScene::meshes 번호다.
    uint32 mesh = 0;
    // 정점을 장면 위치로 옮겨 만들 인스턴스다. NoFlattenedInstance면 지역 정점을 쓰고 여러
    // 인스턴스가 나눠 쓴다.
    uint32 flattenedInstance = NoFlattenedInstance;
    EmbreeScene scene;
};

} // namespace rocks::ignis
