#include "BakeMaterialContextValues.h"

#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material_context {

namespace {

using bake_material::BakeContextField;
using bake_material::BakeContextRule;
using bake_material::BakeContextSource;
using bake_material::BakeMaterialStatus;
using material::MaterialContextFeature;

// 비instance Static 메시에서 상수인 인스턴스 값 이름의 앞부분이다.
constexpr StringView PerInstancePrefix = "PerInstance";

constexpr BakeContextRule ExactRule{BakeMaterialStatus::Exact, false};
constexpr BakeContextRule ExactInstanceRule{BakeMaterialStatus::Exact, true};
constexpr BakeContextRule ApproximateRule{BakeMaterialStatus::Approximate, false};
constexpr BakeContextRule UnsupportedRule{BakeMaterialStatus::Unsupported, false};

// 이름으로 정하는 값 출처다(14.9.3절 "값 출처 테이블"). 여기 없는 값은 형별 기본값이다.
struct NamedSource {
    StringView name;
    BakeContextSource source = BakeContextSource::TypeDefault;
    BakeContextField field = BakeContextField::None;
    float constant[bake_material::BakeContextComponents] = {};
};

constexpr NamedSource NamedSources[] = {
    // 상수(UE 내보내기 값·앞면 부호).
    {"LightBakePass", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"LightVector", BakeContextSource::Constant, BakeContextField::None, {1.0f, 0.0f, 0.0f}},
    {"CameraVector", BakeContextSource::Constant, BakeContextField::None, {0.0f, 0.0f, 1.0f}},
    {"ReflectionVector", BakeContextSource::Constant, BakeContextField::None, {0.0f, 0.0f, -1.0f}},
    {"DecalColor", BakeContextSource::Constant, BakeContextField::None, {1.0f, 1.0f, 1.0f, 1.0f}},
    {"EyeAdaptation", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"IsOrthographic", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"ResolutionFraction", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"ResolutionFractionInverse", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"PreExposure", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"OneOverPreExposure", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"TemporalSampleCount", BakeContextSource::Constant, BakeContextField::None, {1.0f}},
    {"TwoSidedSign", BakeContextSource::Constant, BakeContextField::None, {1.0f}},

    // 통과 함수형(UE 내보내기 TransformVector·TransformPosition·EyeAdaptationInverse).
    {"EyeAdaptationInverse", BakeContextSource::PassThrough, BakeContextField::None, {}},
    {"TransformTranslatedWorldPositionToCamera",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformTranslatedWorldVectorToCamera",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformTranslatedWorldPositionToView",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformTranslatedWorldVectorToView",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformCameraPositionToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformCameraVectorToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformViewPositionToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformViewVectorToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformTranslatedWorldPositionToParticle",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformTranslatedWorldVectorToParticle",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformWorldPositionToParticle",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformWorldVectorToParticle", BakeContextSource::PassThrough, BakeContextField::None, {}},
    {"TransformParticlePositionToWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformParticleVectorToWorld", BakeContextSource::PassThrough, BakeContextField::None, {}},
    {"TransformParticlePositionToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},
    {"TransformParticleVectorToTranslatedWorld",
     BakeContextSource::PassThrough,
     BakeContextField::None,
     {}},

    // 표본점 기하 값.
    {"TexCoord", BakeContextSource::Geometry, BakeContextField::TexCoord, {}},
    {"LightmapUvs", BakeContextSource::Geometry, BakeContextField::LightmapUv, {}},
    {"VertexColor", BakeContextSource::Geometry, BakeContextField::VertexColor, {}},
    {"VertexNormal", BakeContextSource::Geometry, BakeContextField::VertexNormal, {}},
    {"VertexTangent", BakeContextSource::Geometry, BakeContextField::VertexTangent, {}},
    {"TangentToWorld", BakeContextSource::Geometry, BakeContextField::TangentToWorld, {}},
    {"UnMirrored", BakeContextSource::Geometry, BakeContextField::TangentSign, {}},
    {"LocalPosition", BakeContextSource::Geometry, BakeContextField::LocalPosition, {}},
    {"LocalPositionNoShaderOffsets",
     BakeContextSource::Geometry,
     BakeContextField::LocalPosition,
     {}},
    {"PrimitivePosition", BakeContextSource::Geometry, BakeContextField::LocalPosition, {}},
    {"PrimitivePositionNoShaderOffsets",
     BakeContextSource::Geometry,
     BakeContextField::LocalPosition,
     {}},
    {"PreSkinnedPosition", BakeContextSource::Geometry, BakeContextField::LocalPosition, {}},
    {"PreSkinnedNormal", BakeContextSource::Geometry, BakeContextField::LocalNormal, {}},
    {"WorldPosition", BakeContextSource::Geometry, BakeContextField::WorldPosition, {}},
    {"WorldPositionNoShaderOffsets",
     BakeContextSource::Geometry,
     BakeContextField::WorldPosition,
     {}},
    {"TranslatedWorldPosition", BakeContextSource::Geometry, BakeContextField::WorldPosition, {}},
    {"TranslatedWorldPositionNoShaderOffsets",
     BakeContextSource::Geometry,
     BakeContextField::WorldPosition,
     {}},
    {"TransformTangentVectorToWorld",
     BakeContextSource::Geometry,
     BakeContextField::TangentVectorToWorld,
     {}},
    {"TransformTangentNormalToWorld",
     BakeContextSource::Geometry,
     BakeContextField::TangentNormalToWorld,
     {}},
    {"TransformWorldVectorToTangent",
     BakeContextSource::Geometry,
     BakeContextField::WorldVectorToTangent,
     {}},

    // 인스턴스 값(단일 인스턴스라 Instance·Object·PreSkinned가 같다).
    {"ObjectPosition", BakeContextSource::Primitive, BakeContextField::ObjectPosition, {}},
    {"ObjectTranslatedPosition",
     BakeContextSource::Primitive,
     BakeContextField::ObjectPosition,
     {}},
    {"ActorPosition", BakeContextSource::Primitive, BakeContextField::ActorPosition, {}},
    {"ActorTranslatedPosition", BakeContextSource::Primitive, BakeContextField::ActorPosition, {}},
    {"ObjectBounds", BakeContextSource::Primitive, BakeContextField::ObjectBounds, {}},
    {"ObjectRadius", BakeContextSource::Primitive, BakeContextField::ObjectRadius, {}},
    {"ObjectOrientation", BakeContextSource::Primitive, BakeContextField::ObjectOrientation, {}},
    {"ObjectLocalBoundsHalf", BakeContextSource::Primitive, BakeContextField::LocalBoundsHalf, {}},
    {"ObjectLocalBoundsFull", BakeContextSource::Primitive, BakeContextField::LocalBoundsFull, {}},
    {"ObjectLocalBoundsMin", BakeContextSource::Primitive, BakeContextField::LocalBoundsMin, {}},
    {"ObjectLocalBoundsMax", BakeContextSource::Primitive, BakeContextField::LocalBoundsMax, {}},
    {"InstanceLocalBoundsHalf",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsHalf,
     {}},
    {"InstanceLocalBoundsFull",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsFull,
     {}},
    {"InstanceLocalBoundsMin", BakeContextSource::Primitive, BakeContextField::LocalBoundsMin, {}},
    {"InstanceLocalBoundsMax", BakeContextSource::Primitive, BakeContextField::LocalBoundsMax, {}},
    {"PreSkinnedLocalBoundsHalf",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsHalf,
     {}},
    {"PreSkinnedLocalBoundsFull",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsFull,
     {}},
    {"PreSkinnedLocalBoundsMin",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsMin,
     {}},
    {"PreSkinnedLocalBoundsMax",
     BakeContextSource::Primitive,
     BakeContextField::LocalBoundsMax,
     {}},
    {"InstanceToWorld", BakeContextSource::Primitive, BakeContextField::LocalToWorld, {}},
    {"InstanceToWorldDouble", BakeContextSource::Primitive, BakeContextField::LocalToWorld, {}},
    {"LocalToWorldDouble", BakeContextSource::Primitive, BakeContextField::LocalToWorld, {}},
    {"WorldToInstance", BakeContextSource::Primitive, BakeContextField::WorldToLocal, {}},
    {"WorldToInstanceDouble", BakeContextSource::Primitive, BakeContextField::WorldToLocal, {}},
    {"WorldToLocal", BakeContextSource::Primitive, BakeContextField::WorldToLocal, {}},
    {"WorldToLocalDouble", BakeContextSource::Primitive, BakeContextField::WorldToLocal, {}},
    {"TransformLocalPositionToWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalPositionToWorld,
     {}},
    {"TransformLocalPositionToTranslatedWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalPositionToWorld,
     {}},
    {"TransformLocalVectorToWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalVectorToWorld,
     {}},
    {"TransformWorldPositionToLocal",
     BakeContextSource::Primitive,
     BakeContextField::WorldPositionToLocal,
     {}},
    {"TransformTranslatedWorldPositionToLocal",
     BakeContextSource::Primitive,
     BakeContextField::WorldPositionToLocal,
     {}},
    {"TransformWorldVectorToLocal",
     BakeContextSource::Primitive,
     BakeContextField::WorldVectorToLocal,
     {}},
    {"TransformTranslatedWorldVectorToLocal",
     BakeContextSource::Primitive,
     BakeContextField::WorldVectorToLocal,
     {}},
    {"TransformInstancePositionToWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalPositionToWorld,
     {}},
    {"TransformInstancePositionToTranslatedWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalPositionToWorld,
     {}},
    {"TransformInstanceVectorToWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalVectorToWorld,
     {}},
    {"TransformWorldPositionToInstance",
     BakeContextSource::Primitive,
     BakeContextField::WorldPositionToLocal,
     {}},
    {"TransformTranslatedWorldPositionToInstance",
     BakeContextSource::Primitive,
     BakeContextField::WorldPositionToLocal,
     {}},
    {"TransformWorldVectorToInstance",
     BakeContextSource::Primitive,
     BakeContextField::WorldVectorToLocal,
     {}},
    {"TransformTranslatedWorldVectorToInstance",
     BakeContextSource::Primitive,
     BakeContextField::WorldVectorToLocal,
     {}},
    {"TransformInstanceVectorToTranslatedWorld",
     BakeContextSource::Primitive,
     BakeContextField::LocalVectorToWorld,
     {}},
    {"CustomPrimitiveData1",
     BakeContextSource::Primitive,
     BakeContextField::CustomPrimitiveData,
     {}},
    {"CustomPrimitiveData4",
     BakeContextSource::Primitive,
     BakeContextField::CustomPrimitiveData,
     {}},

    // 격자 값과 번역 대상 값.
    {"ViewSize", BakeContextSource::View, BakeContextField::ViewSize, {}},
    {"SceneTexelSize", BakeContextSource::View, BakeContextField::SceneTexelSize, {}},
    {"PixelPosition", BakeContextSource::View, BakeContextField::PixelPosition, {}},
    {"SvPosition", BakeContextSource::View, BakeContextField::SvPosition, {}},
    {"ViewportUv", BakeContextSource::View, BakeContextField::ViewportUv, {}},
    {"ScreenPosition", BakeContextSource::View, BakeContextField::ScreenPosition, {}},
    {"RenderPathDeferred", BakeContextSource::View, BakeContextField::RenderPathDeferred, {}},
    {"RenderPathForwardPlus", BakeContextSource::View, BakeContextField::RenderPathForwardPlus, {}},
    {"CapabilityTierSm5", BakeContextSource::View, BakeContextField::CapabilityTierSm5, {}},
    {"CapabilityTierSm6", BakeContextSource::View, BakeContextField::CapabilityTierSm6, {}},

    // 평가기가 채우는 값.
    {"PixelNormal", BakeContextSource::Evaluator, BakeContextField::None, {}},
};

bool IsOneOf(StringView name, Span<const StringView> names) noexcept {
    for (const StringView candidate : names) {
        if (name == candidate) {
            return true;
        }
    }

    return false;
}

// Vertex 묶음: 표본점 기하 값(정확·인스턴스). 채널 0 TexCoord·TwoSidedSign·PixelNormal만 인스턴스
// 값이 아니다(TexCoord 채널은 훑기가 본다. PixelNormal은 Normal 결과 — 공간은 Normal 진입점 훑기가
// 정한다, 14.9.3절 개정 36).
BakeContextRule VertexRule(StringView name) noexcept {
    const StringView material[] = {"TexCoord", "TwoSidedSign", "PixelNormal"};
    return IsOneOf(name, material) ? ExactRule : ExactInstanceRule;
}

// Primitive 묶음: 정확·인스턴스. DistanceCullFade는 근사 1, PerInstance*는 비instance Static 메시
// 상수라 인스턴스 값이 아니다.
BakeContextRule PrimitiveRule(StringView name) noexcept {
    if (name == StringView("DistanceCullFade")) {
        return ApproximateRule;
    }

    return name.StartsWith(PerInstancePrefix, StringComparison::CaseSensitive) ? ExactRule
                                                                               : ExactInstanceRule;
}

// Lightmap 묶음: LightmapUvs는 표본점 라이트맵 UV(정확·인스턴스), PrecomputedAoMask는 0(근사).
BakeContextRule LightmapRule(StringView name) noexcept {
    return name == StringView("LightmapUvs") ? ExactInstanceRule : ApproximateRule;
}

// View 묶음(굽기 view): 패스 표지·렌더 경로·capability·텍스처 mip 값은 정확, 나머지는 UE 내보내기
// 상수·캔버스 값(근사). 시점 값은 인스턴스 값이 아니다.
BakeContextRule ViewRule(StringView name) noexcept {
    const StringView exact[] = {"LightBakePass",
                                "GlobalIlluminationPass",
                                "RayTracingPass",
                                "ReflectionCapturePass",
                                "ShadowPass",
                                "VirtualizedGeometryPass",
                                "RenderPathDeferred",
                                "RenderPathForwardPlus",
                                "CapabilityTierSm5",
                                "CapabilityTierSm6",
                                "MaterialTextureMipBias",
                                "MaterialTextureDerivativeMultiply"};
    return IsOneOf(name, exact) ? ExactRule : ApproximateRule;
}

// PathTracing 묶음: 버퍼 둘은 미지원, 패스 표지 다섯은 거짓(정확).
BakeContextRule PathTracingRule(StringView name) noexcept {
    const StringView buffers[] = {"PathTracingBufferDefaultUv", "PathTracingBufferTextureLookup"};
    return IsOneOf(name, buffers) ? UnsupportedRule : ExactRule;
}

BakeContextRule FeatureRule(const material::MaterialContextValue& value) noexcept {
    switch (value.feature) {
    case MaterialContextFeature::Vertex:
        return VertexRule(value.name);
    case MaterialContextFeature::Primitive:
        return PrimitiveRule(value.name);
    case MaterialContextFeature::Lightmap:
        return LightmapRule(value.name);
    case MaterialContextFeature::Skin:
        return ExactInstanceRule;
    case MaterialContextFeature::View:
        return ViewRule(value.name);
    case MaterialContextFeature::PathTracing:
        return PathTracingRule(value.name);
    case MaterialContextFeature::Light:
    case MaterialContextFeature::Particle:
    case MaterialContextFeature::Decal:
    case MaterialContextFeature::PostProcess:
    case MaterialContextFeature::Sky:
    case MaterialContextFeature::Volume:
        return ApproximateRule;
    case MaterialContextFeature::Hair:
    case MaterialContextFeature::SpeedTree:
    case MaterialContextFeature::UserInterface:
    case MaterialContextFeature::Xr:
    case MaterialContextFeature::FirstPerson:
    case MaterialContextFeature::MeshPaint:
        return ExactRule;
    case MaterialContextFeature::Scene:
    case MaterialContextFeature::DistanceField:
    case MaterialContextFeature::RuntimeVirtualTexture:
    case MaterialContextFeature::Neural:
    case MaterialContextFeature::PhysicsField:
    case MaterialContextFeature::Water:
        return UnsupportedRule;
    }

    return BakeContextRule{BakeMaterialStatus::Contract, false};
}

// 격자 위치에서 정해져 칸마다 다른 값이다.
bool IsGridPosition(BakeContextField field) noexcept {
    return field == BakeContextField::PixelPosition || field == BakeContextField::SvPosition ||
           field == BakeContextField::ViewportUv || field == BakeContextField::ScreenPosition;
}

// 메시나 컴포넌트에서만 정해져 인스턴스의 변환과 무관한 값이다.
bool IsSameForInstances(BakeContextField field) noexcept {
    switch (field) {
    case BakeContextField::TexCoord:
    case BakeContextField::LightmapUv:
    case BakeContextField::VertexColor:
    case BakeContextField::LocalPosition:
    case BakeContextField::LocalNormal:
    case BakeContextField::LocalBoundsHalf:
    case BakeContextField::LocalBoundsFull:
    case BakeContextField::LocalBoundsMin:
    case BakeContextField::LocalBoundsMax:
    case BakeContextField::CustomPrimitiveData:
        return true;
    default:
        return false;
    }
}

// 값 출처를 규칙에 더한다.
void AddSource(StringView name, BakeContextRule& rule) noexcept {
    if (rule.status == BakeMaterialStatus::Unsupported) {
        rule.source = BakeContextSource::Unsupported;
        return;
    }

    for (const NamedSource& named : NamedSources) {
        if (named.name == name) {
            rule.source = named.source;
            rule.field = named.field;
            for (uint32 component = 0; component < bake_material::BakeContextComponents;
                 ++component) {
                rule.constant[component] = named.constant[component];
            }

            break;
        }
    }

    rule.perLane = rule.source == BakeContextSource::Geometry || IsGridPosition(rule.field);
    const bool isInstanceSource =
        rule.source == BakeContextSource::Geometry || rule.source == BakeContextSource::Primitive;
    rule.dependsOnTransform = name.StartsWith(PerInstancePrefix, StringComparison::CaseSensitive) ||
                              (isInstanceSource && !IsSameForInstances(rule.field));
}

// 문맥 값 테이블에서 이름의 번호다. 없으면 uint32 최댓값이다.
uint32 IndexOf(StringView name) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name == name) {
            return static_cast<uint32>(index);
        }
    }

    return NumericLimits<uint32>::Max();
}

} // namespace

} // namespace rocks::bake_material_context

namespace rocks::bake_material {

BakeContextRule ContextRule(uint32 index) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    if (index >= values.Size()) {
        return BakeContextRule{BakeMaterialStatus::Contract, false};
    }

    BakeContextRule rule = bake_material_context::FeatureRule(values[index]);
    bake_material_context::AddSource(values[index].name, rule);
    return rule;
}

uint32 TexCoordContextIndex() noexcept {
    return bake_material_context::IndexOf("TexCoord");
}

uint32 PixelNormalContextIndex() noexcept {
    return bake_material_context::IndexOf("PixelNormal");
}

uint32 TwoSidedSignContextIndex() noexcept {
    return bake_material_context::IndexOf("TwoSidedSign");
}

uint32 CameraVectorContextIndex() noexcept {
    return bake_material_context::IndexOf("CameraVector");
}

uint32 ReflectionVectorContextIndex() noexcept {
    return bake_material_context::IndexOf("ReflectionVector");
}

} // namespace rocks::bake_material
