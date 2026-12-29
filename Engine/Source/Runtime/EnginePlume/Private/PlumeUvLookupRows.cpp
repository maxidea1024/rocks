#include "PlumeUvLookupRows.h"

#include "PlumeMeshUvMapping.h"
#include "PlumePortVmShared.h"
#include "PlumeUvTriangleSearch.h"

#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

namespace {

using plume_port_vm::SetBool;
using plume_port_vm::SetVec3;
using plume_port_vm::VmFalse;

constexpr uint32 EnabledInput = 0;
constexpr uint32 FirstUvInput = 1;
constexpr uint32 ToleranceInput = FirstUvInput + 2;
constexpr uint32 SecondUvInput = FirstUvInput + 2;

Vec2d InputUv(const PlumeVmExternalContext& context, uint32 input, int32 row) noexcept {
    return Vec2d(static_cast<double>(context.InputFloat(input, row)),
                 static_cast<double>(context.InputFloat(input + 1, row)));
}

// 찾은 결과 한 행이다: 삼각형(없으면 −1)·좌표(float로 — UE FVector3f)·IsValid.
void SetLookup(const PlumeVmExternalContext& context, const PlumeUvLookupSlots& slots, int32 row,
               int32 triangle, const Vec3d& bary) noexcept {
    context.SetOutputInt(slots.triangle, row, triangle);
    SetVec3(
        context, slots.bary, row,
        Vec3(static_cast<float>(bary.x), static_cast<float>(bary.y), static_cast<float>(bary.z)));
    SetBool(context, slots.valid, row, triangle != PlumeUvNoTriangle);
}

// 매핑이 없으면 모든 행 −1·0·거짓, 있으면 Enabled 행만 find(mapping, row, bary)로 찾는다.
template <class Find>
ErrorCode LookupRows(const PlumeVmExternalContext& context, const PlumeMeshUvMapping* mapping,
                     const PlumeUvLookupSlots& slots, const Find& find) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        Vec3d bary(0.0, 0.0, 0.0);
        int32 triangle = PlumeUvNoTriangle;
        if (mapping != nullptr && context.InputInt(EnabledInput, row) != VmFalse) {
            triangle = find(*mapping, row, bary);
        }

        SetLookup(context, slots, row, triangle, bary);
    }

    return ErrorCode::None;
}

} // namespace

ErrorCode PlumeUvLookupAtRows(const PlumeVmExternalContext& context,
                              const PlumeMeshUvMapping* mapping,
                              const PlumeUvLookupSlots& slots) noexcept {
    return LookupRows(context, mapping, slots,
                      [&](const PlumeMeshUvMapping& value, int32 row, Vec3d& bary) noexcept {
                          return value.FindAt(InputUv(context, FirstUvInput, row),
                                              context.InputFloat(ToleranceInput, row), bary);
                      });
}

ErrorCode PlumeUvLookupInAabbRows(const PlumeVmExternalContext& context,
                                  const PlumeMeshUvMapping* mapping,
                                  const PlumeUvLookupSlots& slots) noexcept {
    return LookupRows(context, mapping, slots,
                      [&](const PlumeMeshUvMapping& value, int32 row, Vec3d& bary) noexcept {
                          return value.FindIn(Box2<double>(InputUv(context, FirstUvInput, row),
                                                           InputUv(context, SecondUvInput, row)),
                                              bary);
                      });
}

} // namespace rocks
