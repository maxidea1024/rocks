#include "BakeHlodContextValues.h"

#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_hlod_context {

namespace {

using bake_material::BakeContextField;
using bake_material::BakeContextRule;
using bake_material::BakeContextSource;
using bake_material::BakeHlodTargetFacts;
using bake_material::BakeMaterialStatus;
using shader::ShaderCapabilityTier;

struct NamedRule {
    StringView name;
    BakeContextSource source = BakeContextSource::Constant;
    BakeContextField field = BakeContextField::None;
    // 칸마다 다른 값이다.
    bool perLane = false;
    // 인스턴스의 변환에 기댄다.
    bool dependsOnTransform = false;
};

// 표면 규칙과 다른 값이다. 모두 정확한 값이다. 출처가 Constant인 둘은 0이다.
constexpr NamedRule NamedRules[] = {
    {"LightBakePass", BakeContextSource::Constant, BakeContextField::None, false, false},
    {"IsOrthographic", BakeContextSource::Constant, BakeContextField::None, false, false},
    {"CameraVector", BakeContextSource::Hlod, BakeContextField::HlodCameraVector, true, true},
    {"CameraPosition", BakeContextSource::Hlod, BakeContextField::HlodCameraPosition, true, true},
    {"WorldViewOrigin", BakeContextSource::Hlod, BakeContextField::HlodCameraPosition, true, true},
    {"PixelDepth", BakeContextSource::Hlod, BakeContextField::HlodPixelDepth, false, false},
    {"TwoSidedSign", BakeContextSource::Hlod, BakeContextField::HlodTwoSidedSign, true, false},
    // 평가기가 CameraVector와 PixelNormal로 만든다.
    {"ReflectionVector", BakeContextSource::Evaluator, BakeContextField::None, true, true},
    {"PixelNormal", BakeContextSource::Evaluator, BakeContextField::None, false, true},
    {"PerInstanceCustomData", BakeContextSource::Hlod, BakeContextField::HlodInstanceCustomData,
     false, true},
    {"PerInstanceCustomData3Vector", BakeContextSource::Hlod,
     BakeContextField::HlodInstanceCustomData, false, true},
    {"PerInstanceRandom", BakeContextSource::Hlod, BakeContextField::HlodInstanceRandom, false,
     true},
};

// 번역 대상 값이면 참이고 value에 둔다.
bool FindTargetValue(StringView name, const BakeHlodTargetFacts& facts, bool& value) noexcept {
    if (name == StringView("RenderPathDeferred")) {
        value = facts.isDeferred;
        return true;
    }

    if (name == StringView("RenderPathForwardPlus")) {
        value = !facts.isDeferred;
        return true;
    }

    if (name == StringView("CapabilityTierSm5")) {
        value = facts.capabilityTier == ShaderCapabilityTier::Sm5;
        return true;
    }

    if (name == StringView("CapabilityTierSm6")) {
        value = facts.capabilityTier == ShaderCapabilityTier::Sm6;
        return true;
    }

    return false;
}

} // namespace

} // namespace rocks::bake_hlod_context

namespace rocks::bake_material {

BakeContextRule HlodContextRule(uint32 index, const BakeHlodTargetFacts& facts) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    if (index >= values.Size()) {
        return BakeContextRule{BakeMaterialStatus::Contract, false};
    }

    BakeContextRule rule = ContextRule(index);
    const StringView name = values[index].name;
    bool targetValue = false;
    if (bake_hlod_context::FindTargetValue(name, facts, targetValue)) {
        rule.source = BakeContextSource::Constant;
        rule.field = BakeContextField::None;
        rule.constant[0] = targetValue ? 1.0f : 0.0f;
        return rule;
    }

    for (const bake_hlod_context::NamedRule& named : bake_hlod_context::NamedRules) {
        if (named.name != name) {
            continue;
        }

        rule.status = BakeMaterialStatus::Exact;
        rule.source = named.source;
        rule.field = named.field;
        rule.perLane = named.perLane;
        rule.dependsOnTransform = named.dependsOnTransform;
        for (float& component : rule.constant) {
            component = 0.0f;
        }

        break;
    }

    return rule;
}

} // namespace rocks::bake_material
