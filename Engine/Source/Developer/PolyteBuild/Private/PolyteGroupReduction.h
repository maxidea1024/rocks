#pragma once

#include <Core/Result.h>
#include <PolyteBuild/PolyteDag.h>

#include "PolyteDroppedVoxels.h"
#include "PolyteVoxelSource.h"

// 묶음 하나를 줄여 부모 cluster를 만든다(Docs/Design/Polyte 2.4절 3·4, UE
// FClusterDAG::ReduceGroup).
namespace rocks::polyte_build {

struct GroupReductionInput {
    const PolyteClusterSet* set = nullptr;
    // 자식 cluster 번호다.
    Span<const uint32> children;
    // 자식 차례로 이어 붙인 정점마다의 잠금 표시다. 다른 묶음과 함께 쓰는 위치가 1이다.
    Span<const uint8> locked;
    // 섹션 번호의 상한(가장 큰 번호 + 1)이다.
    uint32 sectionCount = 0;
    bool lerpUvs = true;
    bool preserveArea = false;
    float maxEdgeLengthFactor = 0.0f;
    // voxel의 설정이다. enabled이면 아래 둘도 준다.
    const PolyteVoxelSettings* voxels = nullptr;
    const VoxelSource* voxelSource = nullptr;
    const DroppedVoxels* dropped = nullptr;
    // 자식마다, 부품 공간에 있는 voxel을 놓는 변환이다(메시 공간의 것이면 null). brick과 뺀 칸만
    // 부품 공간이고 나머지 값은 이미 옮겨져 있다. 비어 있으면 모두 메시 공간이다.
    Span<const Placement* const> placements;
    // 자식의 단계 가운데 가장 큰 것이다.
    uint32 level = 0;
    // voxel cluster 하나의 brick 상한이다.
    uint32 brickLimit = PolyteClusterMaxBricks;
    // 하나 남은 voxel cluster를 더 작은 cluster 하나로 줄인다. cluster 수가 줄지 않아도 받아들인다.
    bool shrinkRoot = false;
};

struct GroupReduction {
    explicit GroupReduction(Allocator& allocator) noexcept
        : parents(allocator), dropped(allocator), droppedStarts(allocator) {
    }

    // 부모 cluster다. reduced가 거짓이면 비어 있다. lodSphere·lodError·level·generatingGroup은
    // 호출자가 채운다.
    PolyteClusterSet parents;
    // 이번 축소의 오차(cm)다.
    float error = 0.0f;
    // cluster 수가 자식보다 줄었는지다.
    bool reduced = false;
    PolyteDagIssue issue = PolyteDagIssue::None;
    // voxel로 줄이며 뺀 칸과 부모마다의 시작 자리다(부모 수 + 1개). 삼각형 부모면 둘 다 비어 있다.
    Array<VoxelCell> dropped;
    Array<uint32> droppedStarts;
};

// 자식을 합쳐 절반으로 줄이고 다시 나눈다. voxel을 쓰는 메시는 삼각형과 voxel 가운데 오차가 작은
// 쪽이다. 임시 메모리는 out의 할당기에서 받는다. 오류: 할당 실패, 섹션이 지나치게
// 많음(Unsupported).
Result<void> ReducePolyteGroup(const GroupReductionInput& input, GroupReduction& out) noexcept;

} // namespace rocks::polyte_build
