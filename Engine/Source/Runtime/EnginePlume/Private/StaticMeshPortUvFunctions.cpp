#include "EnginePlumeLog.h"
#include "PlumeUvLookupRows.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"

#include <Core/Diagnostics/Log.h>
#include <Plume/PlumeSystemInstance.h>

// StaticMesh 포트 UV 찾기 함수다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "VM
// 함수" — UE VMGetTriangleCoordAtUV·VMGetTriangleCoordInAabb·VMBuildUvMapping 5059–5179). 찾기는
// SkeletalMesh 포트와 같은 공용 행 함수다(PlumeUvLookupRows.h).
namespace rocks::static_mesh_port_vm {

namespace {

// 출력: Triangle int 0·BaryCoord float 1–3·IsValid int 4다.
constexpr PlumeUvLookupSlots LookupSlots{0, 1, 4};

} // namespace

ErrorCode GetTriangleCoordAtUVRows(const PlumeVmExternalContext& context) noexcept {
    return PlumeUvLookupAtRows(context, StateOf(context).uvMapping.Get(), LookupSlots);
}

ErrorCode GetTriangleCoordInAabbRows(const PlumeVmExternalContext& context) noexcept {
    return PlumeUvLookupInAabbRows(context, StateOf(context).uvMapping.Get(), LookupSlots);
}

ErrorCode BuildUvMappingRows(const PlumeVmExternalContext& context) noexcept {
    if (context.RowCount() <= 0) {
        return ErrorCode::None;
    }

    StaticMeshPortInstanceData& state = MutableStateOf(context);
    const int32 uvSet = context.InputInt(0, 0);
    // UE는 뒤 행이 다르면 check다(출시 빌드에서 빠져 첫 행 값). 첫 행 값을 쓰고 경고한다(PUD351).
    for (int32 row = 1; row < context.RowCount(); ++row) {
        if (context.InputInt(0, row) != uvSet && !state.warnedUvMappingRows) {
            state.warnedUvMappingRows = true;
            Log::Warning(LogEnginePlume,
                         "Plume port StaticMeshPort of system {System}: BuildUvMapping rows "
                         "disagree on UvSet - using {UvSet}",
                         state.instance->SystemName(), uvSet);
            break;
        }
    }

    state.uvMappingSet = uvSet;
    return ErrorCode::None;
}

} // namespace rocks::static_mesh_port_vm
