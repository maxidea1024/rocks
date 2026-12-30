#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSimMesh.h>

// 천 마스크를 다른 시뮬레이션 메시로 옮기는 함수다(Docs/Design/MeshEditor 15.2절 — UE
// ClothingMeshUtils::FVertexParameterMapper).
namespace rocks {

// 대상 정점 하나가 읽는 원본 정점 셋과 섞는 비율이다. 원본 메시 밖의 정점은 비율이 0보다 작거나
// 1보다 클 수 있다.
struct ClothMaskAnchor {
    uint32 vertices[3] = {0, 0, 0};
    Vec3 weights;
};

// target 정점마다 source의 가장 가까운 삼각형과 그 위의 비율을 out에 쓴다(out을 비우고 정점 차례로
// 채운다). out의 allocator를 임시 자료에도 쓴다. 마스크가 여럿이면 한 번만 부른다.
//
// 사용 예:
//   Array<ClothMaskAnchor> anchors(allocator);
//   if (auto found = FindClothMaskAnchors(lower.simMesh, upper.simMesh, anchors); !found) { ... }
//   for (const ClothWeightMap& map : upper.weightMaps) {
//       Array<float> values(allocator);
//       if (auto moved = RemapClothMaskValues(anchors.View(), map.values.View(), values);
//           !moved) { ... }
//   }
//
// 오류: source에 삼각형이 없음·index가 3의 배수가 아니거나 범위 밖·법선 수 ≠ 정점 수·위치나 법선이
// 유한하지 않음 InvalidArgument, 할당 실패. 실패하면 out은 부분적으로 채워질 수 있다.
ROCKS_MESHTOOLS_API Result<void> FindClothMaskAnchors(const ClothSimMesh& target,
                                                      const ClothSimMesh& source,
                                                      Array<ClothMaskAnchor>& out) noexcept;

// source 정점 값을 anchors의 정점으로 옮겨 out에 쓴다(out을 비우고 채운다). 비율 하나가 1이면 그
// 정점 값을 그대로 쓴다. 값은 자르지 않는다.
// 오류: anchors의 번호가 source 밖이거나 옮긴 값이 유한하지 않음 InvalidArgument, 할당 실패.
// 실패하면 out은 부분적으로 채워질 수 있다.
ROCKS_MESHTOOLS_API Result<void> RemapClothMaskValues(Span<const ClothMaskAnchor> anchors,
                                                      Span<const float> source,
                                                      Array<float>& out) noexcept;

} // namespace rocks
