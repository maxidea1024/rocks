#include "SkeletalMeshPortFunctions.h"

#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Text/StringView.h>

// SkeletalMesh 포트 결합 테이블이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.3절 — UE GetVMExternalFunction의 뼈·소켓·bounds·삼각형·
// 정점·UV 찾기 갈래). 성분 수는 VM slot 수다(9.8절).
namespace rocks {

namespace {

namespace skeletal_names = skeletal_mesh_port;
namespace skeletal_vm = skeletal_mesh_port_vm;

struct SkeletalMeshFunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr SkeletalMeshFunctionShape SkeletalMeshBindShapes[] = {
    {skeletal_names::GetPreSkinnedLocalBounds, 0, skeletal_names::LocalBoundsSlots,
     &skeletal_vm::GetPreSkinnedLocalBoundsRows},
    {skeletal_names::GetSkinnedBoneData, 1, skeletal_names::BoneDataSlots,
     &skeletal_vm::GetSkinnedBoneDataRows},
    {skeletal_names::GetSkinnedBoneDataWS, 1, skeletal_names::BoneDataSlots,
     &skeletal_vm::GetSkinnedBoneDataWSRows},
    {skeletal_names::GetSkinnedBoneDataInterpolated, 2, skeletal_names::BoneDataSlots,
     &skeletal_vm::GetSkinnedBoneDataInterpolatedRows},
    {skeletal_names::GetSkinnedBoneDataWSInterpolated, 2, skeletal_names::BoneDataSlots,
     &skeletal_vm::GetSkinnedBoneDataWSInterpolatedRows},
    {skeletal_names::IsValidBone, 1, 1, &skeletal_vm::IsValidBoneRows},
    {skeletal_names::RandomBone, skeletal_names::RandInfoSlots, 1, &skeletal_vm::RandomBoneRows},
    {skeletal_names::GetBoneCount, 0, 1, &skeletal_vm::GetBoneCountRows},
    {skeletal_names::GetParentBone, 1, 1, &skeletal_vm::GetParentBoneRows},
    {skeletal_names::RandomFilteredBone, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomFilteredBoneRows},
    {skeletal_names::GetFilteredBoneCount, 0, 1, &skeletal_vm::GetFilteredBoneCountRows},
    {skeletal_names::GetFilteredBone, 1, 1, &skeletal_vm::GetFilteredBoneRows},
    {skeletal_names::RandomUnfilteredBone, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomUnfilteredBoneRows},
    {skeletal_names::GetUnfilteredBoneCount, 0, 1, &skeletal_vm::GetUnfilteredBoneCountRows},
    {skeletal_names::GetUnfilteredBone, 1, 1, &skeletal_vm::GetUnfilteredBoneRows},
    {skeletal_names::RandomFilteredSocket, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomFilteredSocketRows},
    {skeletal_names::GetFilteredSocketCount, 0, 1, &skeletal_vm::GetFilteredSocketCountRows},
    {skeletal_names::GetFilteredSocket, 1, 1, &skeletal_vm::GetFilteredSocketRows},
    {skeletal_names::GetFilteredSocketTransform, 2, skeletal_names::SocketTransformSlots,
     &skeletal_vm::GetFilteredSocketTransformRows},
    {skeletal_names::RandomFilteredSocketOrBone, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomFilteredSocketOrBoneRows},
    {skeletal_names::GetFilteredSocketOrBoneCount, 0, 1,
     &skeletal_vm::GetFilteredSocketOrBoneCountRows},
    {skeletal_names::GetFilteredSocketOrBone, 1, 1, &skeletal_vm::GetFilteredSocketOrBoneRows},
    {skeletal_names::RandomTriCoord, skeletal_names::RandInfoSlots, skeletal_names::TriCoordSlots,
     &skeletal_vm::RandomTriCoordRows},
    {skeletal_names::IsValidTriCoord, skeletal_names::TriCoordSlots, 1,
     &skeletal_vm::IsValidTriCoordRows},
    {skeletal_names::GetTriangleData, skeletal_names::TriCoordSlots, skeletal_names::BindPoseSlots,
     &skeletal_vm::GetTriangleDataRows},
    {skeletal_names::GetTriangleIndices, 1, 3, &skeletal_vm::GetTriangleIndicesRows},
    {skeletal_names::GetSkinnedTriangleData, skeletal_names::TriCoordSlots,
     skeletal_names::SurfaceSlots, &skeletal_vm::GetSkinnedTriangleDataRows},
    {skeletal_names::GetSkinnedTriangleDataWS, skeletal_names::TriCoordSlots,
     skeletal_names::SurfaceSlots, &skeletal_vm::GetSkinnedTriangleDataWSRows},
    {skeletal_names::GetSkinnedTriangleDataInterpolated, skeletal_names::TriCoordSlots + 1,
     skeletal_names::SurfaceSlots, &skeletal_vm::GetSkinnedTriangleDataInterpolatedRows},
    {skeletal_names::GetSkinnedTriangleDataWSInterpolated, skeletal_names::TriCoordSlots + 1,
     skeletal_names::SurfaceSlots, &skeletal_vm::GetSkinnedTriangleDataWSInterpolatedRows},
    {skeletal_names::GetSkinnedTriangleVertexData, 1, skeletal_names::TriangleVertexSlots,
     &skeletal_vm::GetSkinnedTriangleVertexDataRows},
    {skeletal_names::GetSkinnedTriangleVertexDataWS, 1, skeletal_names::TriangleVertexSlots,
     &skeletal_vm::GetSkinnedTriangleVertexDataWSRows},
    {skeletal_names::GetSkinnedTriangleVertexDataInterpolated, 2,
     skeletal_names::TriangleVertexSlots,
     &skeletal_vm::GetSkinnedTriangleVertexDataInterpolatedRows},
    {skeletal_names::GetSkinnedTriangleVertexDataWSInterpolated, 2,
     skeletal_names::TriangleVertexSlots,
     &skeletal_vm::GetSkinnedTriangleVertexDataWSInterpolatedRows},
    {skeletal_names::GetTriColor, skeletal_names::TriCoordSlots, skeletal_names::ColorSlots,
     &skeletal_vm::GetTriColorRows},
    {skeletal_names::GetTriUV, skeletal_names::TriCoordSlots + 1, skeletal_names::Vec2Slots,
     &skeletal_vm::GetTriUVRows},
    {skeletal_names::GetTriCoordVertices, 1, 3, &skeletal_vm::GetTriangleIndicesRows},
    {skeletal_names::RandomTriangle, skeletal_names::RandInfoSlots, skeletal_names::TriCoordSlots,
     &skeletal_vm::RandomTriangleRows},
    {skeletal_names::GetTriangleCount, 0, 1, &skeletal_vm::GetTriangleCountRows},
    {skeletal_names::RandomFilteredTriangle, skeletal_names::RandInfoSlots,
     skeletal_names::TriCoordSlots, &skeletal_vm::RandomFilteredTriangleRows},
    {skeletal_names::GetFilteredTriangleCount, 0, 1, &skeletal_vm::GetFilteredTriangleCountRows},
    {skeletal_names::GetFilteredTriangle, 1 + skeletal_names::Vec3Slots,
     skeletal_names::TriCoordSlots, &skeletal_vm::GetFilteredTriangleRows},
    {skeletal_names::GetVertexData, 1, skeletal_names::BindPoseSlots,
     &skeletal_vm::GetVertexDataRows},
    {skeletal_names::GetSkinnedVertexData, 1, skeletal_names::SurfaceSlots,
     &skeletal_vm::GetSkinnedVertexDataRows},
    {skeletal_names::GetSkinnedVertexDataWS, 1, skeletal_names::SurfaceSlots,
     &skeletal_vm::GetSkinnedVertexDataWSRows},
    {skeletal_names::GetSkinnedVertexDataInterpolated, 2, skeletal_names::SurfaceSlots,
     &skeletal_vm::GetSkinnedVertexDataInterpolatedRows},
    {skeletal_names::GetSkinnedVertexDataInterpolatedWS, 2, skeletal_names::SurfaceSlots,
     &skeletal_vm::GetSkinnedVertexDataInterpolatedWSRows},
    {skeletal_names::GetVertexColor, 1, skeletal_names::ColorSlots,
     &skeletal_vm::GetVertexColorRows},
    {skeletal_names::GetVertexUV, 2, skeletal_names::Vec2Slots, &skeletal_vm::GetVertexUVRows},
    {skeletal_names::IsValidVertex, 1, 1, &skeletal_vm::IsValidVertexRows},
    {skeletal_names::RandomVertex, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomVertexRows},
    {skeletal_names::GetVertexCount, 0, 1, &skeletal_vm::GetVertexCountRows},
    {skeletal_names::IsValidFilteredVertex, 1, 1, &skeletal_vm::IsValidFilteredVertexRows},
    {skeletal_names::RandomFilteredVertex, skeletal_names::RandInfoSlots, 1,
     &skeletal_vm::RandomFilteredVertexRows},
    {skeletal_names::GetFilteredVertexCount, 0, 1, &skeletal_vm::GetFilteredVertexCountRows},
    {skeletal_names::GetFilteredVertex, 1, 1, &skeletal_vm::GetFilteredVertexRows},
    // UV 찾기: 입력 Enabled·UV·Tolerance(AtUV) 또는 Enabled·UvMin·UvMax(InAabb), 출력
    // Coord·IsValid.
    {skeletal_names::GetTriangleCoordAtUV, 1 + skeletal_names::Vec2Slots + 1,
     skeletal_names::TriCoordSlots + 1, &skeletal_vm::GetTriangleCoordAtUVRows},
    {skeletal_names::GetTriangleCoordInAabb, 1 + 2 * skeletal_names::Vec2Slots,
     skeletal_names::TriCoordSlots + 1, &skeletal_vm::GetTriangleCoordInAabbRows},
};

} // namespace

Result<PlumeVmBoundExternal> BindSkeletalMeshPortFunction(const PlumePortBindInfo& info,
                                                          void* data) noexcept {
    if (info.functionVersion != skeletal_names::FunctionVersion || !info.specifiers.IsEmpty()) {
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
