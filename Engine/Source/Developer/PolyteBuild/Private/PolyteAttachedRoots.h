#pragma once

#include <PolyteBuild/PolyteAttachment.h>
#include <PolyteBuild/PolyteClusterSet.h>

#include "PolytePlacement.h"

// 부품의 정점과 cluster를 붙임이 놓은 자리로 옮긴다(Docs/Design/Polyte 11.3.3절).
namespace rocks::polyte_build {

// 정점 하나의 속성(row는 format.Stride()개)에 붙임의 영향을 적는다. 정점은 붙임의 본을 따라간다.
void WriteAttachmentInfluences(const PolyteAttachment& attachment, const PolyteVertexFormat& format,
                               Span<float> row) noexcept;

// 정점 하나의 속성을 메시 공간으로 옮긴다: 법선, tangent와 그 부호, 본의 영향이다.
void PlaceAttributes(const PolyteAttachment& attachment, const Placement& placement,
                     const PolyteVertexFormat& format, Span<float> row) noexcept;

// from의 cluster 하나를 메시 공간으로 옮겨 to의 끝에 더한다. 상자, 구, 오차도 옮긴 값이다. voxel
// cluster의 brick과 voxelSize만 부품 공간 그대로다: 돌아간 칸은 이 격자로 적을 수 없다. 형식이
// 같아야 한다. 오류: 할당 실패.
Result<void> AppendPlacedCluster(const PolyteClusterSet& from, const PolyteCluster& cluster,
                                 const PolyteAttachment& attachment, const Placement& placement,
                                 PolyteClusterSet& to) noexcept;

} // namespace rocks::polyte_build
