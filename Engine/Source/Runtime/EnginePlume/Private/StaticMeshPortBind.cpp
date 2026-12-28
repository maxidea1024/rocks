#include "StaticMeshPortFunctions.h"

#include "StaticMeshPortNames.h"
#include "StaticMeshPortRowFunctions.h"

#include <Core/Text/StringView.h>

// StaticMesh 포트 결합 테이블이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.5절 "결합" — UE GetVMExternalFunction 2639–3001). 성분 수는 VM slot 수다(입력마다 float 성분
// → int 성분 — 9.8절). 서술 함수 표(StaticMeshPortDesc.cpp)와 같은 차례다.
namespace rocks {

namespace {

namespace names = static_mesh_port;
namespace vm = static_mesh_port_vm;

struct StaticMeshFunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr StaticMeshFunctionShape StaticMeshBindShapes[] = {
    {names::IsValidVertex, 1, 1, &vm::IsValidVertexRows},
    {names::RandomVertex, names::RandInfoSlots, 1, &vm::RandomVertexRows},
    {names::GetVertexCount, 0, 1, &vm::GetVertexCountRows},
    {names::GetVertex, 1, names::SurfaceSlots, &vm::GetVertexRows},
    {names::GetVertexWS, 1, names::SurfaceSlots, &vm::GetVertexWSRows},
    {names::GetVertexWSInterpolated, 2, names::SurfaceSlots, &vm::GetVertexWSInterpolatedRows},
    {names::GetVertexColor, 1, names::ColorSlots, &vm::GetVertexColorRows},
    {names::GetVertexUV, 2, names::Vec2Slots, &vm::GetVertexUVRows},
    {names::IsValidTriangle, 1, 1, &vm::IsValidTriangleRows},
    {names::RandomTriangle, names::RandInfoSlots, names::TriangleSampleSlots,
     &vm::RandomTriangleRows},
    {names::GetTriangleCount, 0, 1, &vm::GetTriangleCountRows},
    {names::IsValidFilteredTriangle, 1, 1, &vm::IsValidFilteredTriangleRows},
    {names::RandomFilteredTriangle, names::RandInfoSlots, names::TriangleSampleSlots,
     &vm::RandomFilteredTriangleRows},
    {names::GetFilteredTriangleCount, 0, 1, &vm::GetFilteredTriangleCountRows},
    {names::GetFilteredTriangleAt, 1, 1, &vm::GetFilteredTriangleAtRows},
    {names::IsValidUnfilteredTriangle, 1, 1, &vm::IsValidUnfilteredTriangleRows},
    {names::RandomUnfilteredTriangle, names::RandInfoSlots, names::TriangleSampleSlots,
     &vm::RandomUnfilteredTriangleRows},
    {names::GetUnfilteredTriangleCount, 0, 1, &vm::GetUnfilteredTriangleCountRows},
    {names::GetUnfilteredTriangleAt, 1, 1, &vm::GetUnfilteredTriangleAtRows},
    {names::GetTriangle, 1 + names::Vec3Slots, names::SurfaceSlots, &vm::GetTriangleRows},
    {names::GetTriangleWS, 1 + names::Vec3Slots, names::SurfaceSlots, &vm::GetTriangleWSRows},
    {names::GetTriangleWSInterpolated, 2 + names::Vec3Slots, names::SurfaceSlots,
     &vm::GetTriangleWSInterpolatedRows},
    {names::GetTriangleColor, 1 + names::Vec3Slots, names::ColorSlots, &vm::GetTriangleColorRows},
    {names::GetTriangleUV, 2 + names::Vec3Slots, names::Vec2Slots, &vm::GetTriangleUVRows},
    {names::GetTriangleIndices, 1, 3, &vm::GetTriangleIndicesRows},
    {names::GetSocketCount, 0, 1, &vm::GetSocketCountRows},
    {names::GetFilteredSocketCount, 0, 1, &vm::GetFilteredSocketCountRows},
    {names::GetUnfilteredSocketCount, 0, 1, &vm::GetUnfilteredSocketCountRows},
    {names::RandomSocket, names::RandInfoSlots, 1, &vm::RandomSocketRows},
    {names::RandomFilteredSocket, names::RandInfoSlots, 1, &vm::RandomFilteredSocketRows},
    {names::RandomUnfilteredSocket, names::RandInfoSlots, 1, &vm::RandomUnfilteredSocketRows},
    {names::GetSocketTransform, 1, names::SocketTransformSlots, &vm::GetSocketTransformRows},
    {names::GetSocketTransformWS, 1, names::SocketTransformSlots, &vm::GetSocketTransformWSRows},
    {names::GetSocketTransformWSInterpolated, 2, names::SocketTransformSlots,
     &vm::GetSocketTransformWSInterpolatedRows},
    {names::GetFilteredSocketTransform, 1, names::SocketTransformSlots,
     &vm::GetFilteredSocketTransformRows},
    {names::GetFilteredSocketTransformWS, 1, names::SocketTransformSlots,
     &vm::GetFilteredSocketTransformWSRows},
    {names::GetFilteredSocketTransformWSInterpolated, 2, names::SocketTransformSlots,
     &vm::GetFilteredSocketTransformWSInterpolatedRows},
    {names::GetUnfilteredSocketTransform, 1, names::SocketTransformSlots,
     &vm::GetUnfilteredSocketTransformRows},
    {names::GetUnfilteredSocketTransformWS, 1, names::SocketTransformSlots,
     &vm::GetUnfilteredSocketTransformWSRows},
    {names::GetUnfilteredSocketTransformWSInterpolated, 2, names::SocketTransformSlots,
     &vm::GetUnfilteredSocketTransformWSInterpolatedRows},
    {names::GetFilteredSocket, 1, 1, &vm::GetFilteredSocketRows},
    {names::GetUnfilteredSocket, 1, 1, &vm::GetUnfilteredSocketRows},
    {names::IsValidSection, 1, 1, &vm::IsValidSectionRows},
    {names::GetSectionTriangleCount, 1, 1, &vm::GetSectionTriangleCountRows},
    {names::RandomSectionTriangle, names::RandInfoSlots + 1, names::TriangleSampleSlots,
     &vm::RandomSectionTriangleRows},
    {names::GetSectionTriangleAt, 2, 1, &vm::GetSectionTriangleAtRows},
    {names::GetFilteredSectionAt, 1, 1, &vm::GetFilteredSectionAtRows},
    {names::GetUnfilteredSectionAt, 1, 1, &vm::GetUnfilteredSectionAtRows},
    {names::GetSectionCount, 0, 1, &vm::GetSectionCountRows},
    {names::GetFilteredSectionCount, 0, 1, &vm::GetFilteredSectionCountRows},
    {names::GetUnfilteredSectionCount, 0, 1, &vm::GetUnfilteredSectionCountRows},
    {names::RandomSection, names::RandInfoSlots, 1, &vm::RandomSectionRows},
    {names::RandomFilteredSection, names::RandInfoSlots, 1, &vm::RandomFilteredSectionRows},
    {names::RandomUnfilteredSection, names::RandInfoSlots, 1, &vm::RandomUnfilteredSectionRows},
    {names::IsValid, 0, 1, &vm::IsValidRows},
    {names::GetPreSkinnedLocalBounds, 0, names::LocalBoundsSlots,
     &vm::GetPreSkinnedLocalBoundsRows},
    {names::GetMeshBounds, 0, names::MeshBoundsSlots, &vm::GetMeshBoundsRows},
    {names::GetMeshBoundsWS, 0, names::MeshBoundsSlots, &vm::GetMeshBoundsWSRows},
    {names::GetLocalToWorld, 0, names::MatrixSlots, &vm::GetLocalToWorldRows},
    {names::GetLocalToWorldInverseTransposed, 0, names::MatrixSlots,
     &vm::GetLocalToWorldInverseTransposedRows},
    {names::GetWorldVelocity, 0, names::Vec3Slots, &vm::GetWorldVelocityRows},
    {names::SetInstanceIndex, 1, 0, &vm::SetInstanceIndexRows},
    {names::GetTriangleCoordAtUV, names::UvAtInSlots, names::UvLookupOutSlots,
     &vm::GetTriangleCoordAtUVRows},
    {names::GetTriangleCoordInAabb, names::UvInAabbInSlots, names::UvLookupOutSlots,
     &vm::GetTriangleCoordInAabbRows},
    {names::BuildUvMapping, 1, 0, &vm::BuildUvMappingRows},
    {names::DeprecatedGetTriColor, names::TriCoordSlots, names::ColorSlots,
     &vm::DeprecatedGetTriColorRows},
    {names::DeprecatedGetTriUV, names::TriCoordSlots + 1, names::Vec2Slots,
     &vm::DeprecatedGetTriUVRows},
    {names::DeprecatedRandomSection, 0, 1, &vm::DeprecatedRandomSectionRows},
    {names::DeprecatedRandomTriCoord, 0, names::TriCoordSlots, &vm::DeprecatedRandomTriCoordRows},
    {names::DeprecatedRandomTriCoordOnSection, 1, names::TriCoordSlots,
     &vm::DeprecatedRandomTriCoordOnSectionRows},
    {names::DeprecatedGetVertexPosition, 1, names::Vec3Slots, &vm::DeprecatedGetVertexPositionRows},
    {names::DeprecatedGetVertexPositionWS, 1, names::Vec3Slots,
     &vm::DeprecatedGetVertexPositionWSRows},
    {names::DeprecatedGetTriPosition, names::TriCoordSlots, names::Vec3Slots,
     &vm::DeprecatedGetTriPositionRows},
    {names::DeprecatedGetTriPositionWS, names::TriCoordSlots, names::Vec3Slots,
     &vm::DeprecatedGetTriPositionWSRows},
    {names::DeprecatedGetTriPositionAndVelocityWS, names::TriCoordSlots, 2 * names::Vec3Slots,
     &vm::DeprecatedGetTriPositionAndVelocityWSRows},
    {names::DeprecatedGetTriTangents, names::TriCoordSlots, 3 * names::Vec3Slots,
     &vm::DeprecatedGetTriTangentsRows},
    {names::DeprecatedGetTriTangentsWS, names::TriCoordSlots, 3 * names::Vec3Slots,
     &vm::DeprecatedGetTriTangentsWSRows},
    {names::DeprecatedGetTriNormal, names::TriCoordSlots, names::Vec3Slots,
     &vm::DeprecatedGetTriNormalRows},
    {names::DeprecatedGetTriNormalWS, names::TriCoordSlots, names::Vec3Slots,
     &vm::DeprecatedGetTriNormalWSRows},
};

} // namespace

Result<PlumeVmBoundExternal> BindStaticMeshPortFunction(const PlumePortBindInfo& info,
                                                        void* data) noexcept {
    if (info.functionVersion != names::FunctionVersion || !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const StaticMeshFunctionShape& shape : StaticMeshBindShapes) {
        if (shape.name == info.function && shape.inputs == info.inputCount &&
            shape.outputs == info.outputCount) {
            return Result<PlumeVmBoundExternal>::Success(
                PlumeVmBoundExternal{shape.function, data});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
