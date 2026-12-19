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

// Surface 진입점에서 굽기가 쓰는 칸이다(14.9.1절 "쓰는 진입점 결과"). Normal 칸은 blend mode가
// normal 채널을 쓸 때만이다(아래 UsedResult — 개정 31).
constexpr StringView SurfaceSlots[] = {"BaseColor", "Emissive", "SurfaceOpacity", "ShadingModel"};
constexpr StringView NormalSlot = "Normal";
constexpr StringView CustomizedUvPrefix = "CustomizedUv";

// 굽기가 쓰는 결과인가다. normalChannel은 blend mode가 normal 채널을 쓰는가(Opaque·Masked —
// 14.9.5절), pixelNormal은 다른 결과에서 PixelNormal이 닿았는가다(Normal 진입점 — 14.9.1절 개정
// 31).
bool UsedResult(const IrResult& result, bool normalChannel, bool pixelNormal) noexcept {
    switch (result.entry) {
    case IrEntry::Surface:
        if (result.slot == NormalSlot) {
            return normalChannel;
        }

        for (const StringView slot : SurfaceSlots) {
            if (result.slot == slot) {
                return true;
            }
        }

        return false;
    case IrEntry::Opacity:
    case IrEntry::OpacityMask:
        return true;
    case IrEntry::Normal:
        return pixelNormal;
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

// 쓰는 결과를 뿌리로 표시하고 피연산자로 닿음을 퍼뜨린다. 피연산자는 값보다 앞 번호다(IrModule
// 6.6절 순서)라 뒤에서부터 한 번이면 된다. 순서·범위 위반은 계약 위반이다(14.9.1절).
void Reach(const material::IrModule& module, bool normalChannel, bool pixelNormal,
           Span<uint8> reached, BakeMaterialScan& out) noexcept {
    const Span<const IrValue> values = module.Values();
    for (const IrResult& result : module.Results()) {
        if (!UsedResult(result, normalChannel, pixelNormal)) {
            continue;
        }

        if (result.value >= values.Size()) {
            Remember(out.contract, BakeScanSite{});
            continue;
        }

        reached[result.value] = 1;
    }

    for (usize index = values.Size(); index > 0; --index) {
        const IrValueId id = static_cast<IrValueId>(index - 1);
        if (reached[id] == 0) {
            continue;
        }

        const IrValue& value = values[id];
        if (value.operandCount > material::MaxIrOperands) {
            Remember(out.contract, SiteOf(value));
            continue;
        }

        for (uint32 at = 0; at < value.operandCount; ++at) {
            const IrValueId operand = value.operands[at];
            if (operand >= id) {
                Remember(out.contract, SiteOf(value));
                continue;
            }

            reached[operand] = 1;
        }
    }
}

// 닿은 값 가운데 PixelNormal 문맥 값이 있는가다.
bool ReachesPixelNormal(Span<const IrValue> values, Span<const uint8> reached,
                        uint32 pixelNormal) noexcept {
    for (usize index = 0; index < values.Size(); ++index) {
        const IrValue& value = values[index];
        if (reached[index] != 0 && value.op == IrOp::Extern &&
            static_cast<uint32>(value.immediate[0]) == pixelNormal) {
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

    // 노멀 칸은 normal 채널을 쓰는 blend mode에서만, Normal 진입점은 다른 결과에서 PixelNormal이
    // 닿을 때만 훑는다(14.9.1절 개정 31). lightBake 번역의 노멀 칸은 접선 공간 값이라(표면 기저)
    // world 노멀만 TransformWorldVectorToTangent로 인스턴스 값이 된다 — 따로 규칙이 없다.
    const bool normalChannel =
        traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked;
    bake_material_scan::Reach(module, normalChannel, false, reached.View(), out);
    if (bake_material_scan::ReachesPixelNormal(values, reached.View(), PixelNormalContextIndex())) {
        bake_material_scan::Reach(module, normalChannel, true, reached.View(), out);
    }

    const uint32 texCoord = TexCoordContextIndex();
    for (usize index = 0; index < values.Size(); ++index) {
        if (reached[index] != 0) {
            bake_material_scan::Classify(values, static_cast<material::IrValueId>(index), texCoord,
                                         out);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_material
