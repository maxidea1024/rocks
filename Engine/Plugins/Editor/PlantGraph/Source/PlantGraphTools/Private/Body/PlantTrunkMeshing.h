#pragma once

#include "PlantBodyWork.h"
#include "PlantDetailValues.h"
#include "PlantTrunkMaterials.h"
#include "PlantTrunkSurface.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlantGraphTools/Body/PlantBody.h>

namespace rocks::plant {

struct PlantTrunkMeshInputs {
    const PlantMeshDetailSettings& settings;
    const PlantDetailValues& values;
    const PlantSkeleton& skeleton;
    Span<const float> baseRadii;
    // 점마다 메시에서 뺄지다.
    Span<const bool> removed;
    Span<const PlantBranchMaterial> materials;
    PlantTrunkSurface surface;
};

// 가지마다 고리를 두르고 끝을 막은 메시를 만든다(Docs/Design/Foliage 17.7절 — UE
// GenerateBranchMeshData). 오류: 정점이 PlantTrunkMesh::MaxVertices를 넘으면 CapacityExceeded,
// 취소, 할당 실패.
Result<void> BuildTrunkMesh(const PlantTrunkMeshInputs& inputs, const PlantBodyWork& work,
                            PlantTrunkMesh& mesh) noexcept;

} // namespace rocks::plant
