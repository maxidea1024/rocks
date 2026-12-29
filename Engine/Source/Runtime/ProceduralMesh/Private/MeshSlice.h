#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralCollisionConvex.h>
#include <ProceduralMesh/ProceduralMeshCapOption.h>
#include <ProceduralMesh/ProceduralMeshSection.h>
#include <ProceduralMesh/SliceCapReport.h>

namespace rocks::detail {

// 자를 메시다. 배열은 PlanMeshSlice가 끝날 때까지 살아 있어야 한다.
struct MeshSliceInput {
    Span<const ProceduralMeshSection> sections;
    Span<const ProceduralCollisionConvex> convexes;
    // 메시와 같은 공간의 평면이다. 앞쪽(거리 > 0)이 남는다.
    Plane<double> plane;
    ProceduralMeshCapOption cap = ProceduralMeshCapOption::NoCap;
    // 빠지는 조각도 만든다.
    bool otherHalf = false;
};

// 메시 하나를 자른 결과다. 컴포넌트를 바꾸기 전에 모두 계산해 둔다.
struct MeshSlicePlan {
    // 새로 만든 자른 면의 자리에 쓰는 값이다(otherSlots).
    static constexpr int32 CapSlot = -1;

    explicit MeshSlicePlan(Allocator& allocator) noexcept
        : keptSections(allocator), otherSections(allocator), otherSlots(allocator),
          keptConvexes(allocator), otherConvexes(allocator) {
    }

    // 남는 조각이다. 구간 번호는 원본과 같고, 새 구간으로 만든 자른 면은 맨 뒤에 붙는다.
    Array<ProceduralMeshSection> keptSections;
    // 빠지는 조각이다. 빈 구간은 넣지 않는다.
    Array<ProceduralMeshSection> otherSections;
    // otherSections와 길이가 같다. 그 구간이 온 원본의 구간 번호이고, 자른 면이면 CapSlot이다.
    Array<int32> otherSlots;
    Array<ProceduralCollisionConvex> keptConvexes;
    Array<ProceduralCollisionConvex> otherConvexes;
    SliceCapReport cap;
    // keptSections의 마지막이 새로 만든 자른 면이다.
    bool addedCapSection = false;
    // 평면이 메시를 자르거나 구간·볼록체를 통째로 빼냈다. 거짓이면 원본을 그대로 두면 된다.
    bool changed = false;
};

// input을 잘라 plan을 채운다(UE SliceProceduralMesh의 계산 — Docs/Design/DynamicMesh 4.5절). 번호나
// 위치가 온전하지 않은 구간과 볼록체는 남는 조각에 그대로 둔다.
//
// plan: 비어 있어야 한다.
// 오류: 단위가 아닌 평면 법선 InvalidArgument, 정점 번호가 uint32를 넘으면 Overflow, 할당 실패
// OutOfMemory. 실패하면 plan을 버린다.
ROCKS_PROCEDURALMESH_API Result<void> PlanMeshSlice(const MeshSliceInput& input,
                                                    MeshSlicePlan& plan) noexcept;

} // namespace rocks::detail
