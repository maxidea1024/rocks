#pragma once

#include <Core/Result.h>
#include <MeshReduction/MeshClusterBuild.h>
#include <PolyteBuild/PolyteClusterSet.h>
#include <PolyteBuild/PolyteDag.h>

#include "PolyteWorkMesh.h"

// 나눈 결과를 PolyteClusterSet으로 옮긴다(Docs/Design/Polyte 2.3절).
namespace rocks::polyte_build {

// cluster 상한이다.
MeshClusterLimits PolyteClusterLimits() noexcept;

// list의 cluster를 set의 끝에 더한다. list는 work의 위치와 index를 나눈 것이다. 삼각형은 섹션끼리
// 모으고 정점은 처음 쓰는 차례로 둔다. lodSphere는 sphere와 같게 둔다. 오류: 할당 실패, 섹션이
// 지나치게 많으면 Unsupported(issue가 TooManyMaterials).
Result<void> AppendPolyteClusters(const WorkMesh& work, const MeshClusterList& list,
                                  PolyteClusterSet& set, PolyteDagIssue& issue) noexcept;

// 삼각형 cluster의 상자, 구, 가장 긴 모서리, 넓이를 정점과 삼각형에서 구한다. lodSphere는 sphere와
// 같게 둔다.
void MeasurePolyteCluster(const PolyteClusterSet& set, PolyteCluster& cluster) noexcept;

// from의 cluster와 데이터를 to의 끝에 옮긴다. 형식이 같아야 한다. 오류: 할당 실패.
Result<void> AppendClusterSet(const PolyteClusterSet& from, PolyteClusterSet& to) noexcept;

// from의 cluster 하나를 그 데이터와 함께 to의 끝에 옮긴다. 오류: 할당 실패.
Result<void> AppendCluster(const PolyteClusterSet& from, const PolyteCluster& cluster,
                           PolyteClusterSet& to) noexcept;

} // namespace rocks::polyte_build
