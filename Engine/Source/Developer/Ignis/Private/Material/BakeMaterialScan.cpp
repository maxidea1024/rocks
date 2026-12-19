#include "BakeMaterialScan.h"

#include "BakeMaterialContextValues.h"
#include "BakeMaterialOperations.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

namespace rocks::bake_material_scan {

namespace {

using bake_material::BakeMaterialScan;
using bake_material::BakeMaterialStatus;
using bake_material::BakeScanSite;
using material::IrEntry;
using material::IrOp;
using material::IrResult;
using material::IrValue;
using material::IrValueId;

// Surface 진입점에서 굽기가 쓰는 칸이다(14.9.1절 "쓰는 진입점 결과").
constexpr StringView SurfaceSlots[] = {"BaseColor", "Emissive", "Normal", "SurfaceOpacity",
                                       "ShadingModel"};
constexpr StringView CustomizedUvPrefix = "CustomizedUv";

bool UsedResult(const IrResult& result) noexcept {
    switch (result.entry) {
    case IrEntry::Surface:
        for (const StringView slot : SurfaceSlots) {
            if (result.slot == slot) {
                return true;
            }
        }

        return false;
    case IrEntry::Opacity:
    case IrEntry::OpacityMask:
    case IrEntry::Normal:
        return true;
    case IrEntry::Vertex:
        return result.slot.StartsWith(CustomizedUvPrefix, StringComparison::CaseSensitive);
    case IrEntry::VertexPrevious:
    case IrEntry::PixelDepthOffset:
    case IrEntry::CustomOutput:
    case IrEntry::Preview:
    case IrEntry::CustomOutputVertex:
    case IrEntry::CustomOutputVertexPrevious:
        return false;
    }

    return false;
}

BakeScanSite SiteOf(const IrValue& value) noexcept {
    BakeScanSite site;
    site.op = value.op;
    site.context = value.op == IrOp::Extern ? static_cast<uint32>(value.immediate[0])
                                            : bake_material::NoContextValue;
    site.node = value.site.node;
    return site;
}

void Remember(Optional<BakeScanSite>& slot, const BakeScanSite& site) noexcept {
    if (!slot.HasValue()) {
        slot = site;
    }
}

// TexCoord 채널 피연산자가 상수 0이 아니면 인스턴스 값이다(14.9.1절 — 채널 0만 재질 공간
// 캔버스에 있다).
bool TexCoordReadsInstance(Span<const IrValue> values, const IrValue& value) noexcept {
    if (value.operandCount == 0) {
        return false;
    }

    const IrValue& channel = values[value.operands[0]];
    return channel.op != IrOp::Constant || channel.type.scalar != material::IrScalar::UInt ||
           channel.immediate[0] != 0;
}

// world 노멀은 normal 채널을 쓰는 blend mode(Opaque·Masked)에서 인스턴스 값이다(14.9.1절).
bool WorldNormalReadsInstance(const material::IrModule& module,
                              const material::MaterialTraitsDesc& traits) noexcept {
    if (traits.tangentSpaceNormal ||
        (traits.blendMode != BlendMode::Opaque && traits.blendMode != BlendMode::Masked)) {
        return false;
    }

    for (const IrResult& result : module.Results()) {
        if (result.entry == IrEntry::Surface && result.slot == StringView("Normal")) {
            return true;
        }
    }

    return false;
}

void Classify(Span<const IrValue> values, IrValueId id, uint32 texCoord,
              BakeMaterialScan& out) noexcept {
    const IrValue& value = values[id];
    const BakeScanSite site = SiteOf(value);
    BakeMaterialStatus status = bake_material::OperationStatus(value.op);
    if (value.op == IrOp::Extern) {
        const bake_material::BakeContextRule rule = bake_material::ContextRule(site.context);
        status = rule.status;
        const bool instance =
            site.context == texCoord ? TexCoordReadsInstance(values, value) : rule.instance;
        if (instance) {
            out.space = BakeMaterialSpace::Instance;
        }
    }

    const bool implicitSample =
        value.op == IrOp::TextureSample &&
        value.immediate[1] == static_cast<uint64>(material::IrTextureMipMode::Implicit);
    if (value.op == IrOp::Ddx || value.op == IrOp::Ddy || implicitSample) {
        Remember(out.derivative, site);
    }

    switch (status) {
    case BakeMaterialStatus::Exact:
        break;
    case BakeMaterialStatus::Approximate:
        Remember(out.approximate, site);
        break;
    case BakeMaterialStatus::Unsupported:
        for (const BakeScanSite& existing : out.unsupported) {
            if (existing == site) {
                return;
            }
        }

        // 할당 실패는 부르는 쪽이 Result로 본다(아래 Scan이 크기를 미리 잡는다).
        (void)out.unsupported.TryPushBack(site);
        break;
    case BakeMaterialStatus::Contract:
        Remember(out.contract, site);
        break;
    }
}

} // namespace

} // namespace rocks::bake_material_scan

namespace rocks::bake_material {

Result<void> ScanBakeMaterial(const material::IrModule& module,
                              const material::MaterialTraitsDesc& traits,
                              BakeMaterialScan& out) noexcept {
    out.space = BakeMaterialSpace::Material;
    out.unsupported.Clear();
    out.approximate.Reset();
    out.derivative.Reset();
    out.contract.Reset();

    const Span<const material::IrValue> values = module.Values();
    Array<uint8> reached(out.unsupported.GetAllocator());
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (uint8& mark : reached) {
        mark = 0;
    }

    if (auto reserved = out.unsupported.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    for (const material::IrResult& result : module.Results()) {
        if (!bake_material_scan::UsedResult(result)) {
            continue;
        }

        if (result.value >= values.Size()) {
            BakeScanSite site;
            out.contract = site;
            continue;
        }

        reached[result.value] = 1;
    }

    // 피연산자는 값보다 앞 번호다(IrModule 6.6절 순서). 뒤에서부터 닿음을 퍼뜨린다.
    for (usize index = values.Size(); index > 0; --index) {
        const material::IrValueId id = static_cast<material::IrValueId>(index - 1);
        if (reached[id] == 0) {
            continue;
        }

        const material::IrValue& value = values[id];
        if (value.operandCount > material::MaxIrOperands) {
            bake_material_scan::Remember(out.contract, bake_material_scan::SiteOf(value));
            continue;
        }

        for (uint32 at = 0; at < value.operandCount; ++at) {
            const material::IrValueId operand = value.operands[at];
            if (operand >= id) {
                bake_material_scan::Remember(out.contract, bake_material_scan::SiteOf(value));
                continue;
            }

            reached[operand] = 1;
        }
    }

    const uint32 texCoord = TexCoordContextIndex();
    for (usize index = 0; index < values.Size(); ++index) {
        if (reached[index] != 0) {
            bake_material_scan::Classify(values, static_cast<material::IrValueId>(index), texCoord,
                                         out);
        }
    }

    if (bake_material_scan::WorldNormalReadsInstance(module, traits)) {
        out.space = BakeMaterialSpace::Instance;
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
