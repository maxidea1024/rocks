#include "BakeSurfacePlan.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <Material/MaterialLightBakeSettings.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

// 표면 계획(Docs/Design/Ignis 14.9.5절 "채널"·14.9.9절 "계획").
namespace rocks::bake_surface {

// IgnisCore는 RenderData에 기대지 않으므로 번호가 같은지 여기서 본다.
static_assert(static_cast<uint8>(BakeBlendMode::Opaque) == static_cast<uint8>(BlendMode::Opaque));
static_assert(static_cast<uint8>(BakeBlendMode::Masked) == static_cast<uint8>(BlendMode::Masked));
static_assert(static_cast<uint8>(BakeBlendMode::Translucent) ==
              static_cast<uint8>(BlendMode::Translucent));
static_assert(static_cast<uint8>(BakeBlendMode::Additive) ==
              static_cast<uint8>(BlendMode::Additive));
static_assert(static_cast<uint8>(BakeBlendMode::Modulate) ==
              static_cast<uint8>(BlendMode::Modulate));
static_assert(static_cast<uint8>(BakeBlendMode::AlphaComposite) ==
              static_cast<uint8>(BlendMode::AlphaComposite));
static_assert(static_cast<uint8>(BakeBlendMode::AlphaHoldout) ==
              static_cast<uint8>(BlendMode::AlphaHoldout));
static_assert(static_cast<uint8>(BakeBlendMode::TranslucentColoredTransmittance) ==
              static_cast<uint8>(BlendMode::TranslucentColoredTransmittance));

namespace {

namespace bake_surface_plan {

using material::IrEntry;
using material::IrModule;
using material::IrResult;
using material::IrScalar;
using material::IrType;
using material::IrValueId;
using material::NoIrValue;

constexpr uint8 ColorComponents = 3;

// 결과 하나를 찾아 형을 확인한다. 없으면 NoIrValue다.
Result<IrValueId> FindRoot(const IrModule& module, IrEntry entry, StringView slot,
                           uint8 components) noexcept {
    for (const IrResult& result : module.Results()) {
        if (result.entry != entry || result.slot != slot) {
            continue;
        }

        if (result.value >= module.Values().Size()) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        const IrType type = module.Values()[result.value].type;
        if (type.scalar != IrScalar::Float || type.components != components || type.IsMatrix()) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<IrValueId>::Success(result.value);
    }

    return Result<IrValueId>::Success(NoIrValue);
}

// ShadingModel 칸은 번호(정수 하나)다.
Result<IrValueId> FindShadingModel(const IrModule& module) noexcept {
    for (const IrResult& result : module.Results()) {
        if (result.entry != IrEntry::Surface || result.slot != "ShadingModel") {
            continue;
        }

        if (result.value >= module.Values().Size()) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        const IrType type = module.Values()[result.value].type;
        const bool integer = type.scalar == IrScalar::UInt || type.scalar == IrScalar::Int;
        if (!integer || !type.IsScalar()) {
            return Result<IrValueId>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<IrValueId>::Success(result.value);
    }

    return Result<IrValueId>::Success(NoIrValue);
}

Result<BakeSurfaceRoots> FindRoots(const IrModule& module) noexcept {
    struct Item {
        IrValueId BakeSurfaceRoots::* root;
        IrEntry entry;
        StringView slot;
        uint8 components;
    };

    const Item items[] = {
        {&BakeSurfaceRoots::baseColor, IrEntry::Surface, "BaseColor", ColorComponents},
        {&BakeSurfaceRoots::emissive, IrEntry::Surface, "Emissive", ColorComponents},
        {&BakeSurfaceRoots::normal, IrEntry::Surface, "Normal", ColorComponents},
        {&BakeSurfaceRoots::opacity, IrEntry::Opacity, "Opacity", 1},
        {&BakeSurfaceRoots::opacityMask, IrEntry::OpacityMask, "OpacityMask", 1},
    };
    BakeSurfaceRoots roots;
    for (const Item& item : items) {
        const auto found = FindRoot(module, item.entry, item.slot, item.components);
        if (!found) {
            return Result<BakeSurfaceRoots>::Failure(found.Error());
        }

        roots.*item.root = found.Value();
    }

    const auto shadingModel = FindShadingModel(module);
    if (!shadingModel) {
        return Result<BakeSurfaceRoots>::Failure(shadingModel.Error());
    }

    roots.shadingModel = shadingModel.Value();
    return Result<BakeSurfaceRoots>::Success(roots);
}

// channels를 만드는 데 필요한 결과만 남긴다.
BakeSurfaceRoots NeededRoots(const BakeSurfaceRoots& all, const BakeSurfacePlan& plan,
                             const BakeSurfaceChannelUse& channels) noexcept {
    const bool perLane = all.shadingModel != NoIrValue;
    const bool mayBeLit = perLane || !plan.unlit;
    const bool mayBeUnlit = perLane || plan.unlit;
    const bool color = channels.albedo || channels.transmission;
    const bool masked = plan.blendMode == BakeBlendMode::Masked;
    const bool weighted = channels.transmission && plan.blendMode != BakeBlendMode::Modulate;

    BakeSurfaceRoots roots;
    if (color) {
        roots.shadingModel = all.shadingModel;
        roots.baseColor = mayBeLit ? all.baseColor : NoIrValue;
    }

    if (channels.emissive || (channels.transmission && mayBeUnlit)) {
        roots.emissive = all.emissive;
    }

    if (channels.normal) {
        roots.normal = all.normal;
    }

    if (channels.opacity && masked) {
        roots.opacityMask = all.opacityMask;
    }

    if ((channels.opacity && !masked) || weighted) {
        roots.opacity = all.opacity;
    }

    return roots;
}

void AddPass(BakeSurfacePlan& plan, const BakeSurfaceRoots& roots,
             const BakeSurfaceChannelUse& channels, uint32 size) noexcept {
    BakeSurfacePass& pass = plan.passes[plan.passCount++];
    pass.channels = channels;
    pass.size = size;
    pass.roots = NeededRoots(roots, plan, channels);
}

// 표본 비교에 쓸 수 있는 유한 값이다. NaN 기준은 아무것도 뚫지 않으므로(비교가 거짓) 0과 같다.
float FiniteClip(float value) noexcept {
    if (math::IsNaN(value)) {
        return 0.0f;
    }

    constexpr float Limit = NumericLimits<float>::Max();
    return math::Clamp(value, -Limit, Limit);
}

} // namespace bake_surface_plan

} // namespace

uint32 BakeMaterialChannelSize(uint32 baseSize, float scale) noexcept {
    const double target = static_cast<double>(baseSize) * scale;
    uint32 size = BakeMaterialSurfaceMinSize;
    while (size < BakeMaterialSurfaceMaxSize && size < target) {
        size *= 2;
    }

    return size;
}

Result<BakeSurfacePlan> MakeBakeSurfacePlan(const material::IrModule& module,
                                            const material::MaterialTraitsDesc& traits,
                                            const MaterialLightBakeSettings& settings,
                                            BakeMaterialSpace space) noexcept {
    using namespace bake_surface_plan;
    if (static_cast<uint8>(traits.blendMode) >
        static_cast<uint8>(BlendMode::TranslucentColoredTransmittance)) {
        return Result<BakeSurfacePlan>::Failure(ErrorCode::InvalidArgument);
    }

    const auto roots = FindRoots(module);
    if (!roots) {
        return Result<BakeSurfacePlan>::Failure(roots.Error());
    }

    BakeSurfacePlan plan;
    plan.blendMode = static_cast<BakeBlendMode>(traits.blendMode);
    plan.twoSided = traits.twoSided;
    plan.castShadowAsMasked = settings.castShadowAsMasked;
    plan.opacityClip = FiniteClip(traits.opacityMaskClipValue);
    plan.channels = BakeChannelsOf(plan.blendMode, plan.castShadowAsMasked);
    plan.diffuseBoost = settings.diffuseBoost;
    plan.emissiveBoost = settings.emissiveBoost;
    plan.unlit = module.ShadingModels() == 1u << static_cast<uint32>(ShadingModel::Unlit);
    plan.options.signedNormal =
        traits.tangentSpaceNormal || traits.domain == MaterialDomain::DeferredDecal;
    if (space == BakeMaterialSpace::Instance) {
        AddPass(plan, roots.Value(), plan.channels, 0);
        return Result<BakeSurfacePlan>::Success(plan);
    }

    const uint32 colorSize =
        BakeMaterialChannelSize(BakeColorChannelBaseSize, settings.exportResolutionScale);
    const uint32 detailSize =
        BakeMaterialChannelSize(BakeDetailChannelBaseSize, settings.exportResolutionScale);
    if (colorSize == detailSize) {
        AddPass(plan, roots.Value(), plan.channels, colorSize);
        return Result<BakeSurfacePlan>::Success(plan);
    }

    BakeSurfaceChannelUse color;
    color.albedo = plan.channels.albedo;
    color.emissive = plan.channels.emissive;
    AddPass(plan, roots.Value(), color, colorSize);

    // blend mode마다 opacity·transmission·normal 가운데 적어도 하나가 있다.
    BakeSurfaceChannelUse detail = plan.channels;
    detail.albedo = false;
    detail.emissive = false;
    AddPass(plan, roots.Value(), detail, detailSize);
    return Result<BakeSurfacePlan>::Success(plan);
}

BakeSurfacePlan MakeBakeVolumeSurfacePlan(const material::MaterialTraitsDesc& traits) noexcept {
    // transmission 1, opacity·emissive 0인 Translucent로 적는다(막지 않고 보이지도 않는다).
    BakeSurfacePlan plan;
    plan.blendMode = BakeBlendMode::Translucent;
    plan.twoSided = traits.twoSided;
    plan.channels = BakeChannelsOf(plan.blendMode, false);
    plan.constant = true;
    plan.passCount = 1;
    plan.passes[0].channels = plan.channels;
    plan.passes[0].size = BakeMaterialSurfaceMinSize;
    return plan;
}

} // namespace rocks::bake_surface
