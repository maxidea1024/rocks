#pragma once

#include <Base/Types.h>
#include <DynamicMesh/MeshIndexPair.h>

namespace rocks {

// 계산의 세기를 정점마다 바꾸는 가중치 맵이다(Docs/Design/MeshModeling 4.3절 — UE
// UWeightMapSetProperties). layer는 MeshAttributes의 정점 가중치 층이고 없는 번호면 쓰지 않는다.
// 가중치 1인 정점은 온 세기, 0인 정점은 minimum이다. 0–1 밖의 가중치는 자른다.
struct MeshWeightMap {
    uint32 layer = InvalidMeshId;
    double minimum = 0.0;
};

} // namespace rocks
