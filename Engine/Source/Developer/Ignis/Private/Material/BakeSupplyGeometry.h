#pragma once

#include "BakeMaterialBatch.h"
#include "BakeNoScaleAxes.h"
#include "BakeSupplySample.h"
#include "BakeSupplyState.h"
#include "BakeSurfaceBasis.h"

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

// 공급의 표본점 기하다(Docs/Design/Ignis 14.9.3절 "기하 값"·"칸 값"·"격자 값"). 자리는
// BakeMaterialSupply::SetPlace가 이미 검사했다(번호가 모두 메시 안이다).
namespace rocks::bake_material {

// instance의 축 크기를 뺀 축이다.
BakeNoScaleAxes NoScaleAxesOf(const BakeSupplyInstance& instance) noexcept;

// 점으로 놓인 묶음(Point·PointQuad)의 자리다. 다른 묶음은 비어 있다.
Span<const BakeSupplyPoint> PointsOf(const BakeSupplyState& state) noexcept;

// lane 칸의 삼각형 번호다(격자와 점 묶음).
uint32 TriangleOf(const BakeSupplyState& state, uint32 lane) noexcept;

// lane 칸의 표본점이다(인스턴스 공간). 격자 묶음의 픽셀 단계에 barycentrics가 없으면 거짓이다.
bool SampleOf(const BakeSupplyState& state, const BakeMaterialBatch& batch, uint32 lane,
              BakeSupplySample& out) noexcept;

// 메시 UV 채널이다. 채널 수보다 큰 번호는 마지막 채널, 채널이 없으면 (0, 0)이다
// (StaticMeshVertexFetch.rsh GetVertexInputTexCoord).
Vec2 MeshTexCoord(const BakeSupplyMesh& mesh, uint32 channel, uint32 vertex) noexcept;

// 표본점의 world 접선 기저다. 꼭짓점에서 만든 뒤 보간한다(StaticMeshVertexFetch.rsh
// GetVertexInputTangentBasis).
BakeSurfaceBasis SurfaceBasis(const BakeSupplyState& state, const BakeNoScaleAxes& axes,
                              const BakeSupplySample& sample) noexcept;

// 굽기 view 격자의 한 변이다(정점 묶음은 1).
uint32 GridSideOf(const BakeSupplyState& state, const BakeMaterialBatch& batch) noexcept;

// lane 칸의 격자 위치다. 픽셀 단계는 texel 중심, 격자 묶음의 정점 단계는 꼭짓점 UV × 한 변(재질
// 공간은 캔버스 UV, 인스턴스 공간은 라이트맵 UV), 정점 묶음은 (½, ½)이다.
Vec2d GridPositionOf(const BakeSupplyState& state, const BakeMaterialBatch& batch,
                     uint32 lane) noexcept;

} // namespace rocks::bake_material
