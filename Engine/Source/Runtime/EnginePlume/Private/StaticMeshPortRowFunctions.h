#pragma once

#include <Core/Error.h>
#include <PlumeVm/PlumeVmExternal.h>

// StaticMesh 포트 VM 행
// 함수다(Docs/Design/Plume/09-DataPorts/09.20.7-Pu8g3StaticMeshFunctions.ko.md — UE VM 함수 본문
// 3586–5344). 결합 테이블(StaticMeshPortBind.cpp)이 이름마다 하나를 준다. userData는
// StaticMeshPortInstanceData다.
namespace rocks::static_mesh_port_vm {

// 정점(StaticMeshPortVertexFunctions.cpp)
ErrorCode IsValidVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexColorRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetVertexPositionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetVertexPositionWSRows(const PlumeVmExternalContext& context) noexcept;

// 삼각형(StaticMeshPortTriangleFunctions.cpp)
ErrorCode IsValidTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredTriangleAtRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidUnfilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomUnfilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredTriangleAtRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleColorRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleIndicesRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriColorRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedRandomTriCoordRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedRandomTriCoordOnSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriPositionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriPositionWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriPositionAndVelocityWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriTangentsRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriTangentsWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriNormalRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedGetTriNormalWSRows(const PlumeVmExternalContext& context) noexcept;

// 소켓(StaticMeshPortSocketFunctions.cpp)
ErrorCode GetSocketCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomUnfilteredSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSocketTransformRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode
GetFilteredSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSocketTransformWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode
GetUnfilteredSocketTransformWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSocketRows(const PlumeVmExternalContext& context) noexcept;

// 섹션·기타(StaticMeshPortSectionFunctions.cpp)
ErrorCode IsValidSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSectionTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomSectionTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSectionTriangleAtRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSectionAtRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSectionAtRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSectionCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSectionCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredSectionCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomUnfilteredSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode DeprecatedRandomSectionRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetPreSkinnedLocalBoundsRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetMeshBoundsRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetMeshBoundsWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetLocalToWorldRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetLocalToWorldInverseTransposedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetWorldVelocityRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode SetInstanceIndexRows(const PlumeVmExternalContext& context) noexcept;

// UV 찾기(StaticMeshPortUvFunctions.cpp)
ErrorCode GetTriangleCoordAtUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleCoordInAabbRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode BuildUvMappingRows(const PlumeVmExternalContext& context) noexcept;

} // namespace rocks::static_mesh_port_vm
