#include "BakeCloudContextValues.h"

#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_cloud_context {

namespace {

using bake_material::BakeContextComponents;
using bake_material::BakeContextField;
using bake_material::BakeContextRule;
using bake_material::BakeContextSource;
using bake_material::BakeMaterialStatus;
using material::MaterialContextFeature;

// cube 면의 시야각(라디안)이다.
constexpr float FaceFieldOfView = 1.57079632679489661923f;

// 표면 규칙과 다른 값이다. 여기 없는 값은 아래 FeatureRule이 묶음으로 정한다.
struct NamedRule {
    StringView name;
    BakeMaterialStatus status = BakeMaterialStatus::Exact;
    BakeContextSource source = BakeContextSource::Constant;
    BakeContextField field = BakeContextField::None;
    float constant[BakeContextComponents] = {};
};

constexpr NamedRule Constant(StringView name, float x, float y = 0.0f, float z = 0.0f,
                             float w = 0.0f) noexcept {
    return NamedRule{name,
                     BakeMaterialStatus::Exact,
                     BakeContextSource::Constant,
                     BakeContextField::None,
                     {x, y, z, w}};
}

constexpr NamedRule Cloud(StringView name, BakeContextField field) noexcept {
    return NamedRule{name, BakeMaterialStatus::Exact, BakeContextSource::Cloud, field, {}};
}

constexpr NamedRule PassThrough(StringView name) noexcept {
    return NamedRule{name,
                     BakeMaterialStatus::Exact,
                     BakeContextSource::PassThrough,
                     BakeContextField::None,
                     {}};
}

constexpr NamedRule NamedRules[] = {
    // 표본점 위치다. 구름은 인스턴스가 없어 local·primitive 위치도 world 위치다.
    Cloud("WorldPosition", BakeContextField::CloudWorldPosition),
    Cloud("WorldPositionNoShaderOffsets", BakeContextField::CloudWorldPosition),
    Cloud("LocalPosition", BakeContextField::CloudWorldPosition),
    Cloud("LocalPositionNoShaderOffsets", BakeContextField::CloudWorldPosition),
    Cloud("PrimitivePosition", BakeContextField::CloudWorldPosition),
    Cloud("PrimitivePositionNoShaderOffsets", BakeContextField::CloudWorldPosition),
    Cloud("TranslatedWorldPosition", BakeContextField::CloudTranslatedPosition),
    Cloud("TranslatedWorldPositionNoShaderOffsets", BakeContextField::CloudTranslatedPosition),
    Cloud("CameraVector", BakeContextField::CloudCameraVector),
    Cloud("ReflectionVector", BakeContextField::CloudReflectionVector),

    // 볼륨 표본 값이다.
    Cloud("CloudSampleAltitude", BakeContextField::CloudAltitude),
    Cloud("CloudSampleAltitudeInLayer", BakeContextField::CloudAltitudeInLayer),
    Cloud("CloudSampleNormAltitudeInLayer", BakeContextField::CloudNormAltitude),
    Cloud("CloudSampleShadowSampleDistance", BakeContextField::CloudShadowDistance),
    Cloud("VolumeSampleConservativeDensity", BakeContextField::CloudConservativeDensity),
    Cloud("CloudEmptySpaceSkippingSphereCenterWorldPosition", BakeContextField::CloudWorldPosition),
    Cloud("CloudEmptySpaceSkippingSphereRadius", BakeContextField::CloudSkippingRadius),

    // 카메라(관측 위치)다.
    Cloud("CameraPosition", BakeContextField::CloudCameraPosition),
    Cloud("WorldViewOrigin", BakeContextField::CloudCameraPosition),
    Cloud("PreViewTranslation", BakeContextField::CloudPreViewTranslation),
    Cloud("PeriodicWorldOrigin", BakeContextField::CloudPeriodicOrigin),
    Cloud("PeriodicWorldOriginPow2", BakeContextField::CloudPeriodicOrigin),
    Constant("ViewFieldOfView", FaceFieldOfView, FaceFieldOfView),
    Constant("ViewTanHalfFieldOfView", 1.0f, 1.0f),
    Constant("ViewCotanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonFieldOfView", FaceFieldOfView, FaceFieldOfView),
    Constant("FirstPersonTanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonCotanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonScale", 1.0f),

    // 접선 기저가 단위 행렬인 정점 값이다.
    Constant("TexCoord", 0.0f),
    Constant("VertexColor", 1.0f, 1.0f, 1.0f, 1.0f),
    Constant("VertexNormal", 0.0f, 0.0f, 1.0f),
    Constant("VertexTangent", 1.0f, 0.0f, 0.0f),
    Constant("PixelNormal", 0.0f, 0.0f, 1.0f),
    Constant("TwoSidedSign", 1.0f),
    Constant("UnMirrored", 1.0f),
    PassThrough("TransformTangentVectorToWorld"),
    PassThrough("TransformWorldVectorToTangent"),
    Cloud("TransformTangentNormalToWorld", BakeContextField::CloudTangentNormal),

    // pass 표지다. capture는 반사 capture이고 원근이다.
    Constant("LightBakePass", 0.0f),
    Constant("ReflectionCapturePass", 1.0f),
    Constant("IsOrthographic", 0.0f),

    // 인스턴스가 없으면 사라지지 않는다(UE GetPerInstanceFadeAmount·GetDistanceCullFade의 1).
    // 런타임 구름 pass는 PRIMITIVE 공급이 없어 지금 0을 준다.
    Constant("PerInstanceFadeAmount", 1.0f),
    Constant("DistanceCullFade", 1.0f),
};

// 셰이더의 0 초기값이다. status는 표면 규칙에서 온다.
BakeContextRule Zero(BakeMaterialStatus status) noexcept {
    BakeContextRule rule;
    rule.status = status;
    rule.source = BakeContextSource::Constant;
    return rule;
}

BakeContextRule RuleOf(const material::MaterialContextValue& value, uint32 index) noexcept {
    for (const NamedRule& named : NamedRules) {
        if (named.name == value.name) {
            BakeContextRule rule;
            rule.status = named.status;
            rule.source = named.source;
            rule.field = named.field;
            for (uint32 component = 0; component < BakeContextComponents; ++component) {
                rule.constant[component] = named.constant[component];
            }

            // 관측 위치에서 정해지는 값만 묶음 공통이다. 인자가 있는 값은 인자가 넓으면 평가기가
            // 넓힌다.
            const bool shared = named.field == BakeContextField::CloudCameraPosition ||
                                named.field == BakeContextField::CloudPreViewTranslation ||
                                named.field == BakeContextField::CloudPeriodicOrigin ||
                                named.field == BakeContextField::CloudTangentNormal;
            rule.perLane = named.source == BakeContextSource::Cloud && !shared;
            return rule;
        }
    }

    BakeContextRule surface = bake_material::ContextRule(index);
    surface.instance = false;
    if (surface.status == BakeMaterialStatus::Unsupported) {
        return surface;
    }

    switch (value.feature) {
    case MaterialContextFeature::Primitive:
        // 인스턴스가 없다. 기본값 인자를 돌려주는 값과 인스턴스별 값은 정확하고, 나머지는 메시가
        // 있어야 하는 값이라 0(근사)이다.
        if (value.defaultArgument != material::NoDefaultArgument) {
            return surface;
        }

        return Zero(value.name.StartsWith("PerInstance", StringComparison::CaseSensitive)
                        ? BakeMaterialStatus::Exact
                        : BakeMaterialStatus::Approximate);
    case MaterialContextFeature::View:
        // 표면과 같은 상수·통과·번역 대상 값이다.
        return surface;
    case MaterialContextFeature::Vertex:
        // TangentToWorld다(형별 기본값 — 단위 행렬).
        surface.source = BakeContextSource::TypeDefault;
        surface.field = BakeContextField::None;
        surface.perLane = false;
        return surface;
    case MaterialContextFeature::Lightmap:
        return Zero(BakeMaterialStatus::Approximate);
    default:
        // 입력 구조체의 칸은 셰이더가 0으로 시작한다. 함수형 값은 표면과 같은 기본값이다.
        return value.form == material::MaterialContextValueForm::Field ||
                       surface.source == BakeContextSource::Geometry
                   ? Zero(surface.status)
                   : surface;
    }
}

} // namespace

} // namespace rocks::bake_cloud_context

namespace rocks::bake_material {

BakeContextRule CloudContextRule(uint32 index) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    if (index >= values.Size()) {
        return BakeContextRule{BakeMaterialStatus::Contract, false};
    }

    return bake_cloud_context::RuleOf(values[index], index);
}

} // namespace rocks::bake_material
