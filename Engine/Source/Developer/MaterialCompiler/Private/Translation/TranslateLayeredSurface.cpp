#include <MaterialSchema/MaterialSurfaceEnums.h>
#include <RenderData/MaterialEnums.h>

#include "../LayeredSurfaceSlots.h"
#include "LoweringContext.h"
#include "SurfaceClosurePlan.h"
#include "SurfaceClosureTree.h"
#include "SurfaceExporter.h"
#include "Translator.h"

// 표면을 closure 여럿으로 내보내기다(Docs/Design/LayeredSurface 8.9절). 예산 루프가 정한 트리
// 모양을 따라 closure 값·공유 기저·연산 값을 진입점 LayeredSurface의 결과로 낸다.
namespace rocks::material::detail {

namespace {

struct ClosureSlotSource {
    LayeredClosureSlot slot;
    SlabValue value;
};

constexpr ClosureSlotSource ClosureSlotSources[] = {
    {LayeredClosureSlot::DiffuseAlbedo, SlabValue::DiffuseAlbedo},
    {LayeredClosureSlot::F0, SlabValue::F0},
    {LayeredClosureSlot::F90, SlabValue::F90},
    {LayeredClosureSlot::Roughness, SlabValue::Roughness},
    {LayeredClosureSlot::Anisotropy, SlabValue::Anisotropy},
    {LayeredClosureSlot::PhaseAnisotropy, SlabValue::PhaseAnisotropy},
    {LayeredClosureSlot::MeanFreePath, SlabValue::MeanFreePath},
    {LayeredClosureSlot::VolumeMeanFreePath, SlabValue::VolumeMeanFreePath},
    {LayeredClosureSlot::ScatterRadius, SlabValue::RadiusScale},
    {LayeredClosureSlot::ScatterProfile, SlabValue::SubsurfaceProfileId},
    {LayeredClosureSlot::Emissive, SlabValue::Emissive},
    {LayeredClosureSlot::HazeRoughness, SlabValue::HazeRoughness},
    {LayeredClosureSlot::HazeWeight, SlabValue::HazeWeight},
    {LayeredClosureSlot::FuzzRoughness, SlabValue::FuzzRoughness},
    {LayeredClosureSlot::FuzzAmount, SlabValue::FuzzAmount},
    {LayeredClosureSlot::FuzzColor, SlabValue::FuzzColor},
    {LayeredClosureSlot::Thickness, SlabValue::Thickness},
    {LayeredClosureSlot::Coverage, SlabValue::Coverage},
    {LayeredClosureSlot::Scatter, SlabValue::Subsurface},
    {LayeredClosureSlot::HasF90, SlabValue::HasF90},
    {LayeredClosureSlot::HasHaze, SlabValue::HasHaze},
    {LayeredClosureSlot::SimpleClearCoat, SlabValue::SimpleClearCoat},
    {LayeredClosureSlot::HasFuzz, SlabValue::HasFuzz},
    {LayeredClosureSlot::HasAnisotropy, SlabValue::HasAnisotropy}};

bool HasFeature(uint16 features, SurfaceFeature feature) noexcept {
    return (features & SurfaceFeatureBit(feature)) != 0;
}

// closure를 내는 블렌드 모드와 저장인가다(10.1절). 불투명은 저장이 closure를 담을 때, 반투명은
// 저장과 상관없이(투명 pass가 바로 조명한다 — LSD25) 낸다. AlphaHoldout과 얇은 표면은 표면 하나다.
bool ExportsClosures(const MaterialTraitsDesc& traits, MaterialSurfaceStorage storage) noexcept {
    switch (traits.blendMode) {
    case BlendMode::Opaque:
    case BlendMode::Masked:
        return storage == MaterialSurfaceStorage::Adaptive;
    case BlendMode::AlphaHoldout:
        return false;
    default:
        return !traits.thinSurface;
    }
}

bool IsTranslucentBlend(BlendMode mode) noexcept {
    return mode != BlendMode::Opaque && mode != BlendMode::Masked;
}

} // namespace

Result<void> Translator::TranslateLayeredSurface(LoweringContext& context, IrValueId surface,
                                                 const MaterialTranslationTarget& target,
                                                 const SurfaceClosurePlan& plan) noexcept {
    const SurfaceRecord* record = FindSurface(surface);
    // slab만 흐르는 표면이다. 그 밖은 pass가 표면 하나를 바꾼다(8.6절 표).
    if (record == nullptr || input_.traits.domain != MaterialDomain::Surface ||
        !ExportsClosures(input_.traits, target.surfaceStorage) ||
        (record->kind != SurfaceKind::Slab && record->kind != SurfaceKind::Operator) ||
        record->flow != SurfaceFlowBit(SurfaceFlow::Slab)) {
        return Result<void>::Success();
    }

    const Guid node = record->node;
    SurfaceExporter exporter(*this, context);
    SurfaceClosureTree tree;
    if (auto exported = exporter.ExportClosures(surface, plan, tree); !exported) {
        return exported;
    }

    auto models = exporter.ClosureShadingModels(tree);
    if (!models) {
        return Result<void>::Failure(models.Error());
    }

    IrLayeredSurface layered;
    layered.closureCount = static_cast<uint8>(tree.closureCount);
    layered.shadingModels = models.Value();
    layered.words = out_.surfaceLayout.uintPerPixel;
    // 무게가 1이 아닐 수 있거나 접선이 있으면 복합 배치가 필요하다. 예산도 같은 조건으로 센다.
    // 반투명은 늘 coverage와 뿌리 투과를 쓴다(10.1절).
    layered.complex = IsTranslucentBlend(input_.traits.blendMode) ||
                      out_.surfaceLayout.materialType == SurfaceMaterialType::MultipleSlabs ||
                      out_.surfaceLayout.complexity > SurfaceComplexity::Single;
    IrValueId normals[LayeredBasisSlotCount] = {};
    IrValueId tangents[LayeredBasisSlotCount] = {};
    for (uint32 index = 0; index < tree.closureCount; ++index) {
        const SurfaceClosure& closure = tree.closures[index];
        const uint8 bit = static_cast<uint8>(1u << index);
        layered.topClosures |= closure.top ? bit : uint8{0};
        layered.bottomClosures |= closure.bottom ? bit : uint8{0};
        const bool anisotropic = HasFeature(closure.features, SurfaceFeature::Anisotropy);
        const IrValueId normal = closure.slab[SlabValue::Normal];
        const IrValueId tangent = anisotropic ? closure.slab[SlabValue::Tangent] : NoIrValue;
        uint32 basis = 0;
        while (basis < layered.basisCount &&
               (normals[basis] != normal || (tangent != NoIrValue && tangents[basis] != NoIrValue &&
                                             tangents[basis] != tangent))) {
            ++basis;
        }

        if (basis >= LayeredBasisSlotCount) {
            return Report(nodegraph::GraphDiagnosticSeverity::Error,
                          MaterialDiagnosticCode::BudgetExceeded, node, Name(),
                          "Surface uses more than 4 different normal and tangent pairs. Share the "
                          "same normal and tangent between surface nodes, or use parameter "
                          "blending.");
        }

        if (basis == layered.basisCount) {
            normals[basis] = normal;
            tangents[basis] = NoIrValue;
            ++layered.basisCount;
        }

        if (tangent != NoIrValue) {
            tangents[basis] = tangent;
            layered.basisTangents |= static_cast<uint8>(1u << basis);
        }

        layered.basisOf[index] = static_cast<uint8>(basis);
    }

    const auto add = [this](StringView slot, IrValueId value) noexcept {
        return results_.TryPushBack(IrResult{IrEntry::LayeredSurface, slot, value});
    };
    for (uint32 index = 0; index < tree.closureCount; ++index) {
        const SurfaceClosure& closure = tree.closures[index];
        for (const ClosureSlotSource& source : ClosureSlotSources) {
            const IrValueId value = closure.slab[source.value];
            if (value == NoIrValue) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto added =
                    add(LayeredClosureSlotNames[index][static_cast<usize>(source.slot)], value);
                !added) {
                return added;
            }
        }

        const IrValueId bottom = closure.bottomNormal != NoIrValue
                                     ? closure.bottomNormal
                                     : closure.slab[SlabValue::Normal];
        if (auto added = add(LayeredClosureSlotNames[index][static_cast<usize>(
                                 LayeredClosureSlot::BottomNormal)],
                             bottom);
            !added) {
            return added;
        }

        // 값이 늘 0이면 specular profile이 없다.
        const IrValueId profile = closure.slab[SlabValue::SpecularProfileId];
        float constant = 0.0f;
        if (!context.ConstantFloat(profile, constant) || constant != 0.0f) {
            layered.specularProfileClosures |= static_cast<uint8>(1u << index);
            if (auto added = add(LayeredClosureSlotNames[index][static_cast<usize>(
                                     LayeredClosureSlot::SpecularProfile)],
                                 profile);
                !added) {
                return added;
            }
        }

        // 비율이 늘 1이면 글린트가 없다. 미분은 해석 미분을 쓰는 pass에서도 맞도록 여기서 구한다.
        const IrValueId density = closure.slab[SlabValue::GlintDensity];
        const IrValueId uv = closure.slab[SlabValue::GlintUv];
        if (context.ConstantFloat(density, constant) && constant == 1.0f) {
            continue;
        }

        auto dx = context.Unary(IrOp::Ddx, uv, NumberRule::FloatOnly);
        auto dy = context.Unary(IrOp::Ddy, uv, NumberRule::FloatOnly);
        if (!dx || !dy) {
            return Result<void>::Failure(dx ? dy.Error() : dx.Error());
        }

        layered.glintClosures |= static_cast<uint8>(1u << index);
        const struct {
            LayeredClosureSlot slot;
            IrValueId value;
        } glint[] = {{LayeredClosureSlot::GlintDensity, density},
                     {LayeredClosureSlot::GlintUv, uv},
                     {LayeredClosureSlot::GlintUvDx, dx.Value()},
                     {LayeredClosureSlot::GlintUvDy, dy.Value()}};
        for (const auto& item : glint) {
            if (auto added =
                    add(LayeredClosureSlotNames[index][static_cast<usize>(item.slot)], item.value);
                !added) {
                return added;
            }
        }
    }

    for (uint32 basis = 0; basis < layered.basisCount; ++basis) {
        if (auto added = add(LayeredNormalSlotNames[basis], normals[basis]); !added) {
            return added;
        }

        if (tangents[basis] != NoIrValue) {
            if (auto added = add(LayeredTangentSlotNames[basis], tangents[basis]); !added) {
                return added;
            }
        }
    }

    layered.operatorCount = static_cast<uint8>(tree.operatorCount);
    for (uint32 index = 0; index < tree.operatorCount; ++index) {
        layered.operators[index] = tree.operators[index];
        if (tree.operands[index] != NoIrValue) {
            if (auto added = add(LayeredOperandSlotNames[index], tree.operands[index]); !added) {
                return added;
            }
        }
    }

    layered_ = layered;
    out_.surfaceLayout.layeredShadingModels = models.Value();
    return Result<void>::Success();
}

} // namespace rocks::material::detail
