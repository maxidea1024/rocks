#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <RenderData/MaterialEnums.h>

#include "Translator.h"

// 머티리얼 설정 규칙이다(Docs/Design/MaterialSystem 6.8절 — UE MaterialShared.cpp:6337–6514
// FinalCompileValidation). ThinTranslucent·SingleLayerWater·AlphaHoldout 규칙은 Translator.cpp에
// 있다. 규칙을 더하거나 조이면 MaterialTranslationRuleVersion을 올린다.
namespace rocks::material::detail {

namespace {

constexpr StringView AbsorptionMediumOutputName = "AbsorptionMediumMaterialOutput";

// 어긋난 설정 규칙 하나다.
struct SettingsRule {
    bool broken = false;
    MaterialDiagnosticCode code = MaterialDiagnosticCode::ShadingModelRule;
    StringView message;
};

bool IsOpaqueOrMasked(BlendMode blend) noexcept {
    return blend == BlendMode::Opaque || blend == BlendMode::Masked;
}

bool IsDecalBlend(BlendMode blend) noexcept {
    return blend == BlendMode::Translucent || blend == BlendMode::TranslucentColoredTransmittance ||
           blend == BlendMode::AlphaComposite || blend == BlendMode::Modulate;
}

bool RefractsByIndex(RefractionMethod method) noexcept {
    return method == RefractionMethod::IndexOfRefraction ||
           method == RefractionMethod::IndexOfRefractionFromF0;
}

} // namespace

Result<void> Translator::CheckMaterialSettings() noexcept {
    const MaterialTraitsDesc& traits = input_.traits;
    const MaterialDomain domain = traits.domain;
    const BlendMode blend = traits.blendMode;
    const auto hasModel = [this](ShadingModel model) noexcept {
        return (shadingModels_ & (1u << static_cast<uint32>(model))) != 0;
    };
    // UE IsUnlit은 집합에 Unlit이 들어 있는지다(EngineTypes.h:761).
    const bool unlit = hasModel(ShadingModel::Unlit);
    // UE IsTranslucencyAfterMotionBlurEnabled는 UI와 decal을 뺀다(MaterialShared.cpp:2027).
    const bool afterMotionBlur = traits.translucency.pass == TranslucencyPass::AfterMotionBlur &&
                                 domain != MaterialDomain::UserInterface &&
                                 domain != MaterialDomain::DeferredDecal;
    bool absorption = false;
    for (const IrCustomOutput& output : out_.module.CustomOutputs()) {
        absorption = absorption || output.name == AbsorptionMediumOutputName;
    }

    const SettingsRule rules[] = {
        {domain == MaterialDomain::Volume && blend != BlendMode::Additive,
         MaterialDiagnosticCode::DomainBlendRule,
         "Volume materials must use the Additive blend mode"},
        {domain == MaterialDomain::LightFunction && blend != BlendMode::Opaque,
         MaterialDiagnosticCode::DomainBlendRule, "Light function materials must be opaque"},
        {traits.allowNegativeEmissive && !unlit, MaterialDiagnosticCode::ShadingModelRule,
         "Only unlit materials can output negative emissive color"},
        {traits.isSky && (!unlit || !IsOpaqueOrMasked(blend)),
         MaterialDiagnosticCode::ShadingModelRule,
         "Sky materials must be opaque or masked, and unlit, because they replace the background"},
        {absorption && !hasModel(ShadingModel::DefaultLit),
         MaterialDiagnosticCode::ShadingModelRule,
         "Absorption Medium output requires the Default Lit shading model"},
        {absorption && !RefractsByIndex(traits.refractionMethod),
         MaterialDiagnosticCode::ShadingModelRule,
         "Absorption Medium output requires an Index Of Refraction refraction method"},
        {domain == MaterialDomain::DeferredDecal && !IsDecalBlend(blend),
         MaterialDiagnosticCode::DomainBlendRule,
         "Deferred decal materials can only use the Translucent, Translucent - Colored "
         "Transmittance, AlphaComposite or Modulate blend mode"},
        {blend == BlendMode::Modulate && afterMotionBlur, MaterialDiagnosticCode::DomainBlendRule,
         "Modulate materials are not supported in the After Motion Blur translucency pass"},
    };
    for (const SettingsRule& rule : rules) {
        if (!rule.broken) {
            continue;
        }

        if (auto reported = Report(nodegraph::GraphDiagnosticSeverity::Error, rule.code,
                                   outputNode_->id, Name(), rule.message);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::material::detail
