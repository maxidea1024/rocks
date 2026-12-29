#pragma once

#include <Core/Error.h>
#include <PlumeVm/PlumeVmExternal.h>

// SkeletalMesh 포트 VM 행 함수다(Docs/Design/Plume/09-DataPorts/
// 09.21.6-Pu8g4SkeletalMeshFunctions.ko.md — UE NDISkeletalMesh_BoneSampling.cpp·VMGetPreSkinned
// LocalBounds). 결합 테이블(SkeletalMeshPortBind.cpp)이 이름마다 하나를 준다. userData는
// SkeletalMeshPortInstanceData다.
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

} // namespace rocks::skeletal_mesh_port_vm
