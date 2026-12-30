#pragma once

#include <Core/Error.h>
#include <PlumeVm/PlumeVmExternal.h>

// SkeletalMesh 포트 VM 행 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md — UE
// NDISkeletalMesh_BoneSampling.cpp·TriangleSampling.cpp·
// VertexSampling.cpp·VMGetPreSkinnedLocalBounds). 결합 테이블(SkeletalMeshPortBind.cpp)이 이름마다
// 하나를 준다. userData는 SkeletalMeshPortInstanceData다.
namespace rocks::skeletal_mesh_port_vm {

// 뼈(SkeletalMeshPortBoneFunctions.cpp)
ErrorCode GetSkinnedBoneDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedBoneDataWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedBoneDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedBoneDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetBoneCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetParentBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredBoneCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomUnfilteredBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredBoneCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetUnfilteredBoneRows(const PlumeVmExternalContext& context) noexcept;

// 소켓·bounds(SkeletalMeshPortSocketFunctions.cpp)
ErrorCode RandomFilteredSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketTransformRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredSocketOrBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketOrBoneCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredSocketOrBoneRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetPreSkinnedLocalBoundsRows(const PlumeVmExternalContext& context) noexcept;

// 삼각형(SkeletalMeshPortTriangleFunctions.cpp — GetTriCoordVertices는 GetTriangleIndicesRows)
ErrorCode RandomTriCoordRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidTriCoordRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleIndicesRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleDataWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleVertexDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedTriangleVertexDataWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode
GetSkinnedTriangleVertexDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode
GetSkinnedTriangleVertexDataWSInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriColorRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredTriangleCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredTriangleRows(const PlumeVmExternalContext& context) noexcept;

// 정점(SkeletalMeshPortVertexFunctions.cpp)
ErrorCode GetVertexDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedVertexDataRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedVertexDataWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedVertexDataInterpolatedRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetSkinnedVertexDataInterpolatedWSRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexColorRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetVertexCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode IsValidFilteredVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode RandomFilteredVertexRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredVertexCountRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetFilteredVertexRows(const PlumeVmExternalContext& context) noexcept;

// UV 찾기(SkeletalMeshPortUvFunctions.cpp)
ErrorCode GetTriangleCoordAtUVRows(const PlumeVmExternalContext& context) noexcept;
ErrorCode GetTriangleCoordInAabbRows(const PlumeVmExternalContext& context) noexcept;

} // namespace rocks::skeletal_mesh_port_vm
