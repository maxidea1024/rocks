#include "BakeMaterialScan.h"

#include "BakeContextTable.h"
#include "BakeCloudRoots.h"
#include "BakeFixedChoice.h"
#include "BakeHlodRoots.h"
#include "BakeMaterialContextValues.h"
#include "BakeMaterialOperations.h"
#include "BakeMaterialStageReach.h"
#include "BakeMaterialTextureSlot.h"

#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialIrTextureSample.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialTraitsDesc.h>

namespace rocks::bake_material_scan {

namespace {

using bake_material::BakeContextField;
using bake_material::BakeContextTable;
using bake_material::BakeFixedChoice;
using bake_material::BakeMaterialScan;
using bake_material::BakeMaterialStatus;
using bake_material::BakeMaterialUse;
using bake_material::BakeScanRoots;
using bake_material::BakeScanSite;
using material::IrEntry;
using material::IrOp;
using material::IrResult;
using material::IrValue;
using material::IrValueId;

// Surface 진입점에서 굽기가 쓰는 칸이다(14.9.1절 "쓰는 진입점 결과"). Normal 칸은 blend mode가
// normal 채널을 쓸 때만이다(아래 UsedResult — 개정 31). SurfaceOpacity는 SSS 칸이라 쓰지 않는다
// (불투명도는 Opacity 진입점 — 개정 54).
constexpr StringView SurfaceSlots[] = {"BaseColor", "Emissive", "ShadingModel"};
constexpr StringView NormalSlot = "Normal";
constexpr StringView EmissiveSlot = "Emissive";

// 굽기가 픽셀 단계 저장 루트로 쓰는 결과인가다. normalChannel은 blend mode가 normal 채널을 쓰는가
// (Opaque·Masked — 14.9.5절)다. Normal 진입점(PixelNormal이 닿을 때)과 Vertex 결과 CustomizedUv
// (픽셀 TexCoord가 읽을 때)는 단계 경계가 더한다(14.9.2절 IG4a2b "단계", 개정 36).
bool UsedSurfaceResult(const IrResult& result, bool normalChannel) noexcept {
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
    case IrEntry::Vertex:
    case IrEntry::VertexPrevious:
    case IrEntry::PixelDepthOffset:
    case IrEntry::CustomOutput:
    case IrEntry::Preview:
    case IrEntry::CustomOutputVertex:
    case IrEntry::CustomOutputVertexPrevious:
    // closure 여럿으로 내보낸 표면이다. 굽기는 함께 있는 Surface 결과(표면 하나)를 쓴다.
    case IrEntry::LayeredSurface:
    // 뒤가 비치는 색은 화면 합성만 쓴다.
    case IrEntry::Transmittance:
    // 밀어내는 높이는 표면의 빛 반사를 바꾸지 않는다.
    case IrEntry::Displacement:
        return false;
    }

    return false;
}

bool UsedResult(const IrResult& result, BakeMaterialUse use, BakeScanRoots roots,
                bool normalChannel) noexcept {
    if (roots == BakeScanRoots::Clip) {
        return result.entry == IrEntry::OpacityMask;
    }

    switch (use) {
    case BakeMaterialUse::Surface:
        return UsedSurfaceResult(result, normalChannel);
    case BakeMaterialUse::Cloud:
        return bake_material::IsBakeCloudResult(result);
    case BakeMaterialUse::Sky:
        return result.entry == IrEntry::Surface && result.slot == EmissiveSlot;
    case BakeMaterialUse::Hlod:
        // MarkHlodResults가 표시한다.
        return false;
    }

    return false;
}

// sparse volume texture 표본의 조각인가다(노드 하나가 네 연산을 만든다).
bool IsSparseVolumeOperation(IrOp op) noexcept {
    return op == IrOp::SparseVolumeMipLevel || op == IrOp::SparseVolumePageTable ||
           op == IrOp::SparseVolumeTileData || op == IrOp::SparseVolumeCombine;
}

// 값의 진단 자리다. sparse volume 조각은 모두 SparseVolumeTileData로 적어 노드마다 진단이 하나다.
BakeScanSite SiteOf(const IrValue& value) noexcept {
    BakeScanSite site;
    site.op = IsSparseVolumeOperation(value.op) ? IrOp::SparseVolumeTileData : value.op;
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

// 쓰는 결과를 픽셀 닿음 뿌리로 표시한다. 범위 밖 값은 계약 위반이다(14.9.1절).
void MarkUsedResults(const material::IrModule& module, BakeMaterialUse use, BakeScanRoots roots,
                     bool normalChannel, Span<uint8> pixel, BakeMaterialScan& out) noexcept {
    const Span<const IrValue> values = module.Values();
    for (const IrResult& result : module.Results()) {
        if (!UsedResult(result, use, roots, normalChannel)) {
            continue;
        }

        if (result.value >= values.Size()) {
            Remember(out.contract, BakeScanSite{});
            continue;
        }

        pixel[result.value] = 1;
    }
}

// HLOD 용도의 뿌리를 표시한다.
void MarkHlodResults(const material::IrModule& module, const material::MaterialTraitsDesc& traits,
                     BakeScanRoots roots, Span<uint8> pixel, BakeMaterialScan& out) noexcept {
    const auto found = bake_material::FindBakeHlodRoots(module, traits);
    if (!found) {
        Remember(out.contract, BakeScanSite{});
        return;
    }

    if (roots == BakeScanRoots::Clip) {
        if (found.Value().opacityMask != material::NoIrValue) {
            pixel[found.Value().opacityMask] = 1;
        }

        return;
    }

    IrValueId values[bake_material::BakeHlodRoots::Count];
    const uint32 count = found.Value().List(values);
    for (uint32 index = 0; index < count; ++index) {
        pixel[values[index]] = 1;
    }
}

// 닿음을 퍼뜨리고 순서·범위 위반을 계약 위반으로 남긴다(14.9.1절).
void Propagate(Span<const IrValue> values, Span<const BakeFixedChoice> choices, Span<uint8> marks,
               bool stopAtInterpolate, BakeMaterialScan& out) noexcept {
    const IrValueId violation =
        bake_material::PropagateBakeMaterialReach(values, marks, stopAtInterpolate, {}, choices);
    if (violation != material::NoIrValue) {
        Remember(out.contract, SiteOf(values[violation]));
    }
}

// 뿌리를 표시한 reached에 단계마다의 닿음을 더한다(14.9.2절 IG4a2b "단계" — 평가기와 같은 경계).
// 정점 닿음의 빈도 Pixel 값은 계약 위반이다(번역기 StageViolation).
Result<void> ReachStages(const material::IrModule& module, const BakeContextTable& table,
                         Span<uint8> reached, BakeMaterialScan& out) noexcept {
    const Span<const IrValue> values = module.Values();
    bake_material::BakeMaterialStageResults results;
    if (!bake_material::FindBakeMaterialStageResults(module, results)) {
        Remember(out.contract, BakeScanSite{});
    }

    Array<BakeFixedChoice> choices(out.unsupported.GetAllocator());
    if (auto found = bake_material::FindBakeFixedChoices(values, table, choices); !found) {
        return found;
    }

    Array<uint8> vertex(out.unsupported.GetAllocator());
    if (auto sized = vertex.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (uint8& mark : vertex) {
        mark = 0;
    }

    Propagate(values, choices.View(), reached, true, out);
    // 규칙이 PixelNormal을 상수로 주면(구름) Normal 결과를 읽지 않는다.
    if (results.normal != material::NoIrValue &&
        bake_material::FindReachedEvaluatorContext(values, reached, table) != material::NoIrValue) {
        reached[results.normal] = 1;
        Propagate(values, choices.View(), reached, true, out);
    }

    // 표면 데이터 생성은 픽셀 TexCoord를 늘 보간한다(Interpolated). 구름은 공급이 채운다.
    const auto texCoordSource = table.Use() == BakeMaterialUse::Cloud
                                    ? bake_material::BakeMaterialTexCoordSource::Supply
                                    : bake_material::BakeMaterialTexCoordSource::Interpolated;
    bake_material::MarkBakeMaterialVertexRoots(values, reached, results,
                                               bake_material::TexCoordContextIndex(),
                                               texCoordSource, vertex.View());
    Propagate(values, choices.View(), vertex.View(), false, out);
    for (usize index = 0; index < values.Size(); ++index) {
        if (vertex[index] == 0) {
            continue;
        }

        if (values[index].frequency == material::IrFrequency::Pixel) {
            Remember(out.contract, SiteOf(values[index]));
        }

        reached[index] = 1;
    }

    return Result<void>::Success();
}

// 텍스처를 읽는 값(TextureSample·TextureSize)의 slot을 남긴다. 피연산자가 텍스처가 아니면 계약
// 위반이고(slots 밖 번호도), 외부(미디어) 텍스처는 미지원이라 slot을 남기지 않는다(Texture 값이
// IGN005를 낸다). sparse volume texture는 SparseVolume* 연산만 읽으므로 여기 오면 계약 위반이다.
void AddTexture(Span<const IrValue> values, usize slots, const IrValue& value,
                BakeMaterialScan& out) noexcept {
    if (value.operandCount == 0 || value.operands[0] >= values.Size() ||
        values[value.operands[0]].op != IrOp::Texture) {
        Remember(out.contract, SiteOf(value));
        return;
    }

    const IrValue& texture = values[value.operands[0]];
    if (texture.type.texture == material::IrTextureKind::External) {
        return;
    }

    if (texture.type.texture == material::IrTextureKind::SparseVolumeTexture ||
        bake_material::BakeTextureSlotOf(texture) >= slots) {
        Remember(out.contract, SiteOf(value));
        return;
    }

    const bool sampled = value.op == IrOp::TextureSample;
    const uint32 slot = bake_material::BakeTextureSlotOf(texture);
    // 배열 둘의 자리는 ScanBakeMaterial이 미리 잡는다.
    bake_material::BakeScanTexture* found = nullptr;
    for (bake_material::BakeScanTexture& existing : out.textures) {
        if (existing.slot == slot) {
            found = &existing;
            break;
        }
    }

    if (found == nullptr) {
        (void)out.textures.TryPushBack(
            bake_material::BakeScanTexture{slot, false, value.site.node});
        found = &out.textures[out.textures.Size() - 1];
    }

    if (sampled) {
        found->sampled = true;
        return;
    }

    for (const uint32 existing : out.sizedTextures) {
        if (existing == slot) {
            return;
        }
    }

    (void)out.sizedTextures.TryPushBack(slot);
}

// quad 미분을 쓰는 표본인지다(gather는 mip 0을 읽는다). Bias도 quad 미분의 수준에 더한다.
bool SamplesWithDerivative(const IrValue& value) noexcept {
    if (value.op != IrOp::TextureSample ||
        (value.immediate[3] & material::IrTextureGatherMask) != 0) {
        return false;
    }

    return value.immediate[1] == static_cast<uint64>(material::IrTextureMipMode::Implicit) ||
           value.immediate[1] == static_cast<uint64>(material::IrTextureMipMode::Bias);
}

// 문맥 값 field가 읽는 하늘 자료를 reads에 더한다.
void AddSkyReads(BakeContextField field, bake_material::BakeSkyReads& reads) noexcept {
    switch (field) {
    case BakeContextField::SkyMainLightDirection:
    case BakeContextField::SkyMainLightIlluminance:
    case BakeContextField::SkyAtmosphericLightVector:
    case BakeContextField::SkyAtmosphericLightColor:
    case BakeContextField::SkyAtmosphereLightDirection:
    case BakeContextField::SkyAtmosphereLightIlluminance:
    case BakeContextField::SkyAtmosphereGroundIlluminance:
        reads.lights = true;
        break;
    case BakeContextField::SkyAtmosphereViewLuminance:
        reads.viewLuminance = true;
        break;
    case BakeContextField::SkyAtmosphereAerialPerspective:
        reads.aerialPerspective = true;
        break;
    default:
        break;
    }
}

// 문맥 값 CustomPrimitiveData가 읽는 번호다. 번역기가 번호를 상수로 준다. 상수가 아니면 모든
// 번호다.
uint64 CustomPrimitiveDataReads(Span<const IrValue> values, const IrValue& value) noexcept {
    constexpr uint32 Count = static_cast<uint32>(material::MaxCustomPrimitiveDataFloats);
    constexpr uint64 All = (uint64{1} << Count) - 1;
    if (value.operandCount == 0 || value.operands[0] >= values.Size() ||
        values[value.operands[0]].op != IrOp::Constant) {
        return All;
    }

    const uint32 first = static_cast<uint32>(values[value.operands[0]].immediate[0]);
    const uint64 components = (uint64{1} << value.type.components) - 1;
    return first < Count ? (components << first) & All : 0;
}

void Classify(Span<const IrValue> values, usize slots, IrValueId id, const BakeContextTable& table,
              uint32 texCoord, BakeMaterialScan& out) noexcept {
    const IrValue& value = values[id];
    const BakeScanSite site = SiteOf(value);
    BakeMaterialStatus status = bake_material::OperationStatus(value.op);
    if (value.op == IrOp::Extern) {
        // 테이블 밖 번호는 계약 위반이다.
        const bake_material::BakeContextRule rule =
            site.context < table.Size()
                ? table.Rule(site.context)
                : bake_material::BakeContextRule{BakeMaterialStatus::Contract, false};
        status = rule.status;
        AddSkyReads(rule.field, out.skyReads);
        if (rule.field == BakeContextField::CustomPrimitiveData) {
            out.customPrimitiveData |= CustomPrimitiveDataReads(values, value);
        }

        const bool readsUv =
            site.context == texCoord && rule.source == bake_material::BakeContextSource::Geometry;
        const bool instance = readsUv ? TexCoordReadsInstance(values, value) : rule.instance;
        if (instance) {
            out.readsInstance = true;
        }

        if (rule.dependsOnTransform) {
            Remember(out.transform, site);
        }
    }

    if (value.op == IrOp::SubsurfaceProfile) {
        Remember(out.profile, site);
    }

    // 미디어 텍스처는 굽기 시점에 프레임이 없다. 번역이 이미 거부하므로 손으로 만든 IR에서만 온다.
    if (value.op == IrOp::Texture && value.type.texture == material::IrTextureKind::External) {
        status = BakeMaterialStatus::Unsupported;
    }

    if (value.op == IrOp::TextureSize || value.op == IrOp::TextureSample) {
        AddTexture(values, slots, value, out);
    }

    // decal 표본은 굽지 않는 decal 머티리얼에만 있다.
    if (value.op == IrOp::TextureSample &&
        ((value.immediate[3] >> material::IrTextureDecalShift) & 1u) != 0) {
        Remember(out.contract, site);
    }

    if (value.op == IrOp::Ddx || value.op == IrOp::Ddy || SamplesWithDerivative(value)) {
        Remember(out.derivative, site);
    }

    if (value.op == IrOp::Ddx || value.op == IrOp::Ddy) {
        Remember(out.explicitDerivative, site);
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

// mark가 뿌리를 표시하면 거기서 닿는 값을 훑어 out을 채운다(앞 값을 비운다).
template <typename Mark>
Result<void> ScanFrom(const material::IrModule& module, const BakeContextTable& table,
                      BakeMaterialScan& out, Mark&& mark) noexcept {
    if (table.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.readsInstance = false;
    out.transform.Reset();
    out.unsupported.Clear();
    out.textures.Clear();
    out.sizedTextures.Clear();
    out.approximate.Reset();
    out.derivative.Reset();
    out.explicitDerivative.Reset();
    out.profile.Reset();
    out.assignsProfile = false;
    out.contract.Reset();
    out.skyReads = bake_material::BakeSkyReads{};
    out.customPrimitiveData = 0;

    const Span<const material::IrValue> values = module.Values();
    Array<uint8> reached(out.unsupported.GetAllocator());
    if (auto sized = reached.TryResize(values.Size()); !sized) {
        return sized;
    }

    for (uint8& value : reached) {
        value = 0;
    }

    if (auto reserved = out.unsupported.TryReserve(values.Size()); !reserved) {
        return reserved;
    }

    const usize slots = module.Textures().Size();
    if (auto reserved = out.textures.TryReserve(slots); !reserved) {
        return reserved;
    }

    if (auto reserved = out.sizedTextures.TryReserve(slots); !reserved) {
        return reserved;
    }

    // Normal 진입점은 PixelNormal이 닿을 때만, CustomizedUv 결과는 픽셀 TexCoord가 읽는 것만
    // 훑는다(14.9.1절 개정 31, 14.9.2절 IG4a2b "단계", 개정 36).
    mark(reached.View());
    if (auto staged = ReachStages(module, table, reached.View(), out); !staged) {
        return staged;
    }

    for (const material::IrValue& value : values) {
        const Guid profile{value.immediate[0], value.immediate[1]};
        out.assignsProfile = out.assignsProfile || (value.op == material::IrOp::SubsurfaceProfile &&
                                                    !(profile == Guid{}));
    }

    const uint32 texCoord = bake_material::TexCoordContextIndex();
    for (usize index = 0; index < values.Size(); ++index) {
        if (reached[index] != 0) {
            Classify(values, slots, static_cast<IrValueId>(index), table, texCoord, out);
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace rocks::bake_material_scan

namespace rocks::bake_material {

Result<void> ScanBakeMaterial(const material::IrModule& module,
                              const material::MaterialTraitsDesc& traits,
                              const BakeContextTable& table, BakeMaterialScan& out,
                              BakeScanRoots roots) noexcept {
    // 노멀 칸은 normal 채널을 쓰는 blend mode에서만 훑는다(14.9.1절 개정 31). lightBake 번역의 노멀
    // 칸은 접선 공간 값이라(표면 기저) world 노멀만 TransformWorldVectorToTangent로 인스턴스 값이
    // 된다 — 따로 규칙이 없다.
    const bool normalChannel =
        traits.blendMode == BlendMode::Opaque || traits.blendMode == BlendMode::Masked;
    return bake_material_scan::ScanFrom(module, table, out, [&](Span<uint8> reached) noexcept {
        if (table.Use() == BakeMaterialUse::Hlod) {
            bake_material_scan::MarkHlodResults(module, traits, roots, reached, out);
            return;
        }

        bake_material_scan::MarkUsedResults(module, table.Use(), roots, normalChannel, reached,
                                            out);
    });
}

Result<void> ScanBakeMaterialValues(const material::IrModule& module, const BakeContextTable& table,
                                    Span<const material::IrValueId> values,
                                    BakeMaterialScan& out) noexcept {
    for (const material::IrValueId value : values) {
        if (value != material::NoIrValue && value >= module.Values().Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return bake_material_scan::ScanFrom(module, table, out, [&](Span<uint8> reached) noexcept {
        for (const material::IrValueId value : values) {
            if (value != material::NoIrValue) {
                reached[value] = 1;
            }
        }
    });
}

} // namespace rocks::bake_material
