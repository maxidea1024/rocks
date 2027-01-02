#include "BakeHlodRoots.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

namespace rocks::bake_hlod_roots {

namespace {

using bake_material::BakeHlodNormalSpace;
using bake_material::BakeHlodRoots;
using material::IrEntry;
using material::IrOp;
using material::IrScalar;
using material::IrType;
using material::IrValue;
using material::IrValueId;

constexpr uint8 VectorComponents = 3;
// 형이 정수 하나인 칸(ShadingModel)의 표지다.
constexpr uint8 IntegerSlot = 0;

struct Slot {
    IrValueId BakeHlodRoots::* root;
    IrEntry entry;
    StringView name;
    // float 성분 수다. 정수 하나면 IntegerSlot이다.
    uint8 components;
};

constexpr Slot Slots[BakeHlodRoots::Count] = {
    {&BakeHlodRoots::baseColor, IrEntry::Surface, "BaseColor", VectorComponents},
    {&BakeHlodRoots::emissive, IrEntry::Surface, "Emissive", VectorComponents},
    {&BakeHlodRoots::metallic, IrEntry::Surface, "Metallic", 1},
    {&BakeHlodRoots::specular, IrEntry::Surface, "Specular", 1},
    {&BakeHlodRoots::roughness, IrEntry::Surface, "Roughness", 1},
    {&BakeHlodRoots::ambientOcclusion, IrEntry::Surface, "AmbientOcclusion", 1},
    {&BakeHlodRoots::opacityMask, IrEntry::OpacityMask, "OpacityMask", 1},
    {&BakeHlodRoots::shadingModel, IrEntry::Surface, "ShadingModel", IntegerSlot},
    {&BakeHlodRoots::normal, IrEntry::Surface, "Normal", VectorComponents},
};

bool HasSlotType(const IrType& type, uint8 components) noexcept {
    if (components == IntegerSlot) {
        return type.IsScalar() && (type.scalar == IrScalar::UInt || type.scalar == IrScalar::Int);
    }

    return type.scalar == IrScalar::Float && type.components == components && !type.IsMatrix();
}

bool IsContextValue(const IrValue& value, StringView name) noexcept {
    const Span<const material::MaterialContextValue> table = material::MaterialContextValues();
    return value.op == IrOp::Extern && value.immediate[0] < table.Size() &&
           table[static_cast<usize>(value.immediate[0])].name == name;
}

// world 노멀을 만드는 값이 접선 공간 노멀 하나의 변환이면 그 인자로 바꾼다. 그래야 인스턴스의
// 변환에 기대지 않는다.
void ResolveNormal(Span<const IrValue> values, BakeHlodRoots& roots) noexcept {
    if (roots.normal == material::NoIrValue) {
        return;
    }

    const IrValue& value = values[roots.normal];
    if (IsContextValue(value, "VertexNormal")) {
        roots.normal = material::NoIrValue;
        return;
    }

    const bool isTransform = IsContextValue(value, "TransformTangentNormalToWorld") &&
                             value.operandCount == 1 && value.operands[0] < roots.normal;
    if (isTransform && HasSlotType(values[value.operands[0]].type, VectorComponents)) {
        roots.normal = value.operands[0];
        return;
    }

    roots.normalSpace = BakeHlodNormalSpace::World;
}

} // namespace

} // namespace rocks::bake_hlod_roots

namespace rocks::bake_material {

uint32 BakeHlodRoots::List(material::IrValueId (&out)[Count]) const noexcept {
    uint32 count = 0;
    for (const bake_hlod_roots::Slot& slot : bake_hlod_roots::Slots) {
        if (this->*slot.root != material::NoIrValue) {
            out[count++] = this->*slot.root;
        }
    }

    return count;
}

Result<BakeHlodRoots> FindBakeHlodRoots(const material::IrModule& module,
                                        const material::MaterialTraitsDesc& traits) noexcept {
    namespace steps = bake_hlod_roots;
    const Span<const material::IrValue> values = module.Values();
    BakeHlodRoots roots;
    for (const material::IrResult& result : module.Results()) {
        for (const steps::Slot& slot : steps::Slots) {
            if (result.entry != slot.entry || result.slot != slot.name) {
                continue;
            }

            if (result.value >= values.Size() ||
                !steps::HasSlotType(values[result.value].type, slot.components)) {
                return Result<BakeHlodRoots>::Failure(ErrorCode::InvalidArgument);
            }

            roots.*slot.root = result.value;
        }
    }

    if (traits.blendMode != BlendMode::Masked) {
        roots.opacityMask = material::NoIrValue;
    }

    steps::ResolveNormal(values, roots);
    return Result<BakeHlodRoots>::Success(roots);
}

} // namespace rocks::bake_material
