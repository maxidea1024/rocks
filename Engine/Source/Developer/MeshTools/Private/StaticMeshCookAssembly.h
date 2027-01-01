#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>

#include "MeshAssemblyCollect.h"
#include "MeshDisplacementInput.h"
#include "MeshPolyteBuild.h"

// 정적 조립 메시의 쿠킹이다(Docs/Design/Polyte 11.7절).
namespace rocks::mesh_cook {

// 부품을 빌드하고 계층, 대체 메시, 펼친 메시를 만든다. mesh는 바탕의 빌드 결과(정점 순서를 바꾸기
// 전)이고 displacement는 바탕의 것이다. 결과는 BuildAssemblyMeshPolyte와 같고 out.unmergedParts의
// 번호는 쿠킹하는 메시의 것이다. 계약: assembly가 비지 않았다.
//
// 오류(진단은 context.failure): CheckPolyteSettings와 높이 그림의 오류, 부품을 빌드하는
// 오류(BuildReferencedLod), 한 cluster에 섹션이 지나치게 많이 모임 PolyteTooManyMaterials(부품 없는
// 그림을 남기지 않는다), 할당 실패.
Result<void> BuildStaticMeshAssembly(CookContext& context, NamePool& names,
                                     const StaticMeshBuildResult& mesh,
                                     const VirtualGeometrySettings& settings,
                                     Span<const MeshDisplacementSource> displacement,
                                     const MeshAssemblyInput& assembly, MeshPolyteBuild& out,
                                     StaticMeshBuildResult& expanded) noexcept;

// 펼친 메시만 만든다. BuildStaticMeshAssembly의 expanded와 bit까지 같다. 계층을 인코딩하지 않고
// voxel 계층도 만들지 않으므로, voxel을 켠 계층에서만 머티리얼이 넘치는 메시는 성공한다. Registry를
// 보지 않는다. 계약과 오류는 BuildStaticMeshAssembly와 같다.
Result<void> ExpandStaticMeshAssembly(CookContext& context, NamePool& names,
                                      const StaticMeshBuildResult& mesh,
                                      const VirtualGeometrySettings& settings,
                                      Span<const MeshDisplacementSource> displacement,
                                      const MeshAssemblyInput& assembly,
                                      StaticMeshBuildResult& out) noexcept;

} // namespace rocks::mesh_cook
