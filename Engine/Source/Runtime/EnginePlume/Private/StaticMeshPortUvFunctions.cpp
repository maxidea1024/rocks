#include "EnginePlumeLog.h"
#include "PlumeMeshUvMapping.h"
#include "PlumeUvTriangleSearch.h"
#include "StaticMeshPortFunctionShared.h"
#include "StaticMeshPortRowFunctions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Rect.h>
#include <Plume/PlumeSystemInstance.h>

// StaticMesh 포트 UV 찾기 함수다(Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "VM
// 함수" — UE VMGetTriangleCoordAtUV·VMGetTriangleCoordInAabb·VMBuildUvMapping 5059–5179).
namespace rocks::static_mesh_port_vm {

namespace {

constexpr uint32 EnabledInput = 0;
constexpr uint32 FirstUvInput = 1;
constexpr uint32 ToleranceInput = FirstUvInput + 2;
constexpr uint32 SecondUvInput = FirstUvInput + 2;
constexpr uint32 BaryOutput = 1;
constexpr uint32 ValidOutput = 4;

Vec2d InputUv(const PlumeVmExternalContext& context, uint32 input, int32 row) noexcept {
    return Vec2d(static_cast<double>(context.InputFloat(input, row)),
                 static_cast<double>(context.InputFloat(input + 1, row)));
}

// 찾은 결과 한 행이다: 삼각형(없으면 −1)·좌표(float로 — UE FVector3f)·IsValid.
void SetLookup(const PlumeVmExternalContext& context, int32 row, int32 triangle,
               const Vec3d& bary) noexcept {
    context.SetOutputInt(0, row, triangle);
    SetVec3(
        context, BaryOutput, row,
        Vec3(static_cast<float>(bary.x), static_cast<float>(bary.y), static_cast<float>(bary.z)));
    SetBool(context, ValidOutput, row, triangle != PlumeUvNoTriangle);
}

// 매핑이 없으면 모든 행 −1·0·거짓, 있으면 Enabled 행만 find(mapping, row, bary)로 찾는다.
template <class Find>
ErrorCode LookupRows(const PlumeVmExternalContext& context, const Find& find) noexcept {
    const PlumeMeshUvMapping* mapping = StateOf(context).uvMapping.Get();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec3d bary(0.0, 0.0, 0.0);
        int32 triangle = PlumeUvNoTriangle;
        if (mapping != nullptr && context.InputInt(EnabledInput, row) != VmFalse) {
            triangle = find(*mapping, row, bary);
        }

        SetLookup(context, row, triangle, bary);
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode GetTriangleCoordAtUVRows(const PlumeVmExternalContext& context) noexcept {
    return LookupRows(context,
                      [&](const PlumeMeshUvMapping& mapping, int32 row, Vec3d& bary) noexcept {
                          return mapping.FindAt(InputUv(context, FirstUvInput, row),
                                                context.InputFloat(ToleranceInput, row), bary);
                      });
}

ErrorCode GetTriangleCoordInAabbRows(const PlumeVmExternalContext& context) noexcept {
    return LookupRows(context,
                      [&](const PlumeMeshUvMapping& mapping, int32 row, Vec3d& bary) noexcept {
                          return mapping.FindIn(Box2<double>(InputUv(context, FirstUvInput, row),
                                                             InputUv(context, SecondUvInput, row)),
                                                bary);
                      });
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
