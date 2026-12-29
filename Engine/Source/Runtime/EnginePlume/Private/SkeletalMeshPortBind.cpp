#include "SkeletalMeshPortFunctions.h"

#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortRowFunctions.h"

#include <Core/Text/StringView.h>

// SkeletalMesh 포트 결합 테이블이다(Docs/Design/Plume/09-DataPorts/
// 09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.3절 — UE GetVMExternalFunction의 뼈·소켓·bounds·삼각형·
// 정점·UV 찾기 갈래). 성분 수는 VM slot 수다(9.8절).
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
    {names::RandomTriCoord, names::RandInfoSlots, names::TriCoordSlots, &vm::RandomTriCoordRows},
    {names::IsValidTriCoord, names::TriCoordSlots, 1, &vm::IsValidTriCoordRows},
    {names::GetTriangleData, names::TriCoordSlots, names::BindPoseSlots, &vm::GetTriangleDataRows},
    {names::GetTriangleIndices, 1, 3, &vm::GetTriangleIndicesRows},
    {names::GetSkinnedTriangleData, names::TriCoordSlots, names::SurfaceSlots,
     &vm::GetSkinnedTriangleDataRows},
    {names::GetSkinnedTriangleDataWS, names::TriCoordSlots, names::SurfaceSlots,
     &vm::GetSkinnedTriangleDataWSRows},
    {names::GetSkinnedTriangleDataInterpolated, names::TriCoordSlots + 1, names::SurfaceSlots,
     &vm::GetSkinnedTriangleDataInterpolatedRows},
    {names::GetSkinnedTriangleDataWSInterpolated, names::TriCoordSlots + 1, names::SurfaceSlots,
     &vm::GetSkinnedTriangleDataWSInterpolatedRows},
    {names::GetSkinnedTriangleVertexData, 1, names::TriangleVertexSlots,
     &vm::GetSkinnedTriangleVertexDataRows},
    {names::GetSkinnedTriangleVertexDataWS, 1, names::TriangleVertexSlots,
     &vm::GetSkinnedTriangleVertexDataWSRows},
    {names::GetSkinnedTriangleVertexDataInterpolated, 2, names::TriangleVertexSlots,
     &vm::GetSkinnedTriangleVertexDataInterpolatedRows},
    {names::GetSkinnedTriangleVertexDataWSInterpolated, 2, names::TriangleVertexSlots,
     &vm::GetSkinnedTriangleVertexDataWSInterpolatedRows},
    {names::GetTriColor, names::TriCoordSlots, names::ColorSlots, &vm::GetTriColorRows},
    {names::GetTriUV, names::TriCoordSlots + 1, names::Vec2Slots, &vm::GetTriUVRows},
    {names::GetTriCoordVertices, 1, 3, &vm::GetTriangleIndicesRows},
    {names::RandomTriangle, names::RandInfoSlots, names::TriCoordSlots, &vm::RandomTriangleRows},
    {names::GetTriangleCount, 0, 1, &vm::GetTriangleCountRows},
    {names::RandomFilteredTriangle, names::RandInfoSlots, names::TriCoordSlots,
     &vm::RandomFilteredTriangleRows},
    {names::GetFilteredTriangleCount, 0, 1, &vm::GetFilteredTriangleCountRows},
    {names::GetFilteredTriangle, 1 + names::Vec3Slots, names::TriCoordSlots,
     &vm::GetFilteredTriangleRows},
    {names::GetVertexData, 1, names::BindPoseSlots, &vm::GetVertexDataRows},
    {names::GetSkinnedVertexData, 1, names::SurfaceSlots, &vm::GetSkinnedVertexDataRows},
    {names::GetSkinnedVertexDataWS, 1, names::SurfaceSlots, &vm::GetSkinnedVertexDataWSRows},
    {names::GetSkinnedVertexDataInterpolated, 2, names::SurfaceSlots,
     &vm::GetSkinnedVertexDataInterpolatedRows},
    {names::GetSkinnedVertexDataInterpolatedWS, 2, names::SurfaceSlots,
     &vm::GetSkinnedVertexDataInterpolatedWSRows},
    {names::GetVertexColor, 1, names::ColorSlots, &vm::GetVertexColorRows},
    {names::GetVertexUV, 2, names::Vec2Slots, &vm::GetVertexUVRows},
    {names::IsValidVertex, 1, 1, &vm::IsValidVertexRows},
    {names::RandomVertex, names::RandInfoSlots, 1, &vm::RandomVertexRows},
    {names::GetVertexCount, 0, 1, &vm::GetVertexCountRows},
    {names::IsValidFilteredVertex, 1, 1, &vm::IsValidFilteredVertexRows},
    {names::RandomFilteredVertex, names::RandInfoSlots, 1, &vm::RandomFilteredVertexRows},
    {names::GetFilteredVertexCount, 0, 1, &vm::GetFilteredVertexCountRows},
    {names::GetFilteredVertex, 1, 1, &vm::GetFilteredVertexRows},
    // UV 찾기: 입력 Enabled·UV·Tolerance(AtUV) 또는 Enabled·UvMin·UvMax(InAabb), 출력
    // Coord·IsValid.
    {names::GetTriangleCoordAtUV, 1 + names::Vec2Slots + 1, names::TriCoordSlots + 1,
     &vm::GetTriangleCoordAtUVRows},
    {names::GetTriangleCoordInAabb, 1 + 2 * names::Vec2Slots, names::TriCoordSlots + 1,
     &vm::GetTriangleCoordInAabbRows},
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
