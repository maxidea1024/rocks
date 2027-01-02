#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Transform.h>
#include <Foliage/Display/FoliageMeshLook.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

// 식생마다 놓는 메시 하나다. 정적 메시 타입(FoliageTypeStaticMesh)은 하나이고 변환도 하나(항등)다.
// Actor의 메시만 그리는 타입(FoliageTypeActor::staticMeshOnly)은 Actor의 메시마다 하나다.
//
// 사용 예(식생 하나가 그리는 메시의 자리를 모두 얻는다):
//   auto pose = plant.ToTransform();
//   for (usize index = 0; pose && index < piece.transforms.Size(); ++index) {
//       Draw(piece.mesh, piece.Place(pose.Value(), index));
//   }
struct ROCKS_FOLIAGE_API FoliageMeshPiece : FoliageMeshLook {
    // 자리가 plant인 식생이 index째 메시를 놓는 변환이다. plant와 같은 공간의 값이다.
    // 비틀림(shear)은 버린다. index는 transforms의 번호다.
    Transform Place(const Transform& plant, usize index) const noexcept;

    // 식생들이 이 조각을 놓는 자리 전부의 해시다. placements는 그 식생들의
    // FoliageCellComponent::PlacementHash다. 메시와 재질은 들지 않는다.
    ContentHash HashPlaced(const ContentHash& placements) const noexcept;

    // 식생의 원점에 대한 변환이다. 비어 있지 않다.
    Array<Transform> transforms{FoliageAllocator()};
    // transforms에 항등이 아닌 것이 있을 수 있다. 정적 메시 타입은 늘 false다.
    bool hasOffsets = false;
    // 타입 에셋에 저장된 조각의 번호다. 메시가 빈 조각은 건너뛰지만 번호는 차지하므로, 앞의 조각이
    // 비어도 뒤의 번호가 바뀌지 않는다.
    uint32 part = 0;
};

} // namespace rocks
