#include "PlumeUvLookupRows.h"
#include "SkeletalMeshPortFunctionShared.h"
#include "SkeletalMeshPortNames.h"
#include "SkeletalMeshPortRowFunctions.h"

// SkeletalMesh 포트 UV 찾기 함수다(Docs/Design/Plume/09-DataPorts/09.21.8-Pu8g4UvMapping.ko.md "VM
// 함수" — UE NDISkeletalMesh_TriangleSampling.cpp GetTriangleCoordAtUV·GetTriangleCoordInAabb).
// 찾기는 StaticMesh 포트와 같은 공용 행 함수이고, 출력은 Coord(BaryCoord 0–2·Tri 3)·IsValid 4다.
// 매핑은 초기화가 연다(9.21.5절 초기화 9).
namespace rocks::skeletal_mesh_port_vm {

namespace {

namespace skeletal_names = skeletal_mesh_port;

constexpr PlumeUvLookupSlots LookupSlots{skeletal_names::Vec3Slots, 0,
                                         skeletal_names::TriCoordSlots};

} // namespace

ErrorCode GetTriangleCoordAtUVRows(const PlumeVmExternalContext& context) noexcept {
    return PlumeUvLookupAtRows(context, StateOf(context).uvMapping.Get(), LookupSlots);
}

ErrorCode GetTriangleCoordInAabbRows(const PlumeVmExternalContext& context) noexcept {
    return PlumeUvLookupInAabbRows(context, StateOf(context).uvMapping.Get(), LookupSlots);
}

} // namespace rocks::skeletal_mesh_port_vm
