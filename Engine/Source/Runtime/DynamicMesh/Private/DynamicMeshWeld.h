#pragma once

#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 두 정점을 합치면 함께 붙는 모서리들의 판정이다. 고리의 차례와 상관없이 답이 같도록 모든 이웃을
// 본다.
struct SharedNeighbors {
    // 두 정점이 함께 아는 정점이 있다.
    bool any = false;
    // 붙일 두 모서리 가운데 경계가 아닌 것이 있다. 붙이면 한 모서리에 셋이 모인다.
    bool blocked = false;
    // 붙이면 두 삼각형이 같은 세 정점을 쓴다.
    bool folds = false;
    // 붙일 두 삼각형이 같은 방향으로 돈다.
    bool turns = false;
};

// from을 to에 합칠 때 두 정점이 함께 아는 정점을 모두 본다. except의 정점은 보지 않는다.
SharedNeighbors FindSharedNeighbors(const DynamicMesh& mesh, uint32 from, uint32 to,
                                    const MeshIndexPair& except) noexcept;

} // namespace rocks::detail
