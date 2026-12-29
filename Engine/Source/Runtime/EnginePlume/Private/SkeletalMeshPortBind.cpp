#include "SkeletalMeshPortFunctions.h"

#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Text/StringView.h>

// SkeletalMesh 포트 결합 테이블이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.3절 — UE GetVMExternalFunction의 뼈·소켓·bounds 갈래).
// 성분 수는 VM slot 수다(9.8절). 삼각형·정점 함수는 PU8g4c, UV 찾기는 PU8g4d가 더한다.
namespace rocks {

namespace {

namespace names = skeletal_mesh_port;
namespace vm = skeletal_mesh_port_vm;

struct SkeletalMeshFunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr SkeletalMeshFunctionShape SkeletalMeshBindShapes[] = {
    {names::GetPreSkinnedLocalBounds, 0, names::LocalBoundsSlots,
     &vm::GetPreSkinnedLocalBoundsRows},
    {names::GetSkinnedBoneData, 1, names::BoneDataSlots, &vm::GetSkinnedBoneDataRows},
    {names::GetSkinnedBoneDataWS, 1, names::BoneDataSlots, &vm::GetSkinnedBoneDataWSRows},
    {names::GetSkinnedBoneDataInterpolated, 2, names::BoneDataSlots,
     &vm::GetSkinnedBoneDataInterpolatedRows},
    {names::GetSkinnedBoneDataWSInterpolated, 2, names::BoneDataSlots,
     &vm::GetSkinnedBoneDataWSInterpolatedRows},
    {names::IsValidBone, 1, 1, &vm::IsValidBoneRows},
    {names::RandomBone, names::RandInfoSlots, 1, &vm::RandomBoneRows},
    {names::GetBoneCount, 0, 1, &vm::GetBoneCountRows},
    {names::GetParentBone, 1, 1, &vm::GetParentBoneRows},
    {names::RandomFilteredBone, names::RandInfoSlots, 1, &vm::RandomFilteredBoneRows},
    {names::GetFilteredBoneCount, 0, 1, &vm::GetFilteredBoneCountRows},
    {names::GetFilteredBone, 1, 1, &vm::GetFilteredBoneRows},
    {names::RandomUnfilteredBone, names::RandInfoSlots, 1, &vm::RandomUnfilteredBoneRows},
    {names::GetUnfilteredBoneCount, 0, 1, &vm::GetUnfilteredBoneCountRows},
    {names::GetUnfilteredBone, 1, 1, &vm::GetUnfilteredBoneRows},
    {names::RandomFilteredSocket, names::RandInfoSlots, 1, &vm::RandomFilteredSocketRows},
    {names::GetFilteredSocketCount, 0, 1, &vm::GetFilteredSocketCountRows},
    {names::GetFilteredSocket, 1, 1, &vm::GetFilteredSocketRows},
    {names::GetFilteredSocketTransform, 2, names::SocketTransformSlots,
     &vm::GetFilteredSocketTransformRows},
    {names::RandomFilteredSocketOrBone, names::RandInfoSlots, 1,
     &vm::RandomFilteredSocketOrBoneRows},
    {names::GetFilteredSocketOrBoneCount, 0, 1, &vm::GetFilteredSocketOrBoneCountRows},
    {names::GetFilteredSocketOrBone, 1, 1, &vm::GetFilteredSocketOrBoneRows},
};

} // namespace

Result<PlumeVmBoundExternal> BindSkeletalMeshPortFunction(const PlumePortBindInfo& info,
                                                          void* data) noexcept {
    if (info.functionVersion != names::FunctionVersion || !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const SkeletalMeshFunctionShape& shape : SkeletalMeshBindShapes) {
        if (shape.name == info.function && shape.inputs == info.inputCount &&
            shape.outputs == info.outputCount) {
            return Result<PlumeVmBoundExternal>::Success(
                PlumeVmBoundExternal{shape.function, data});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
