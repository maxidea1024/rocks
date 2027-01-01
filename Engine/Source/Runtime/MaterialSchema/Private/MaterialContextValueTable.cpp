#include <MaterialSchema/MaterialContextValue.h>

// 문맥 값 표다(Docs/Design/MaterialSystem 19.3.2·19.13.5절). 원본은 UE 5.8
// BaseMaterialExpressions.ini의 외부 코드 선언 101개(CFG/BaseMaterialExpressions.ini:1038–)와
// 노드가 읽는 템플릿 필드다. 이름은 19.5절 규칙으로 바꿨고(Get 접두·WS 접미 제거, 상표 이름, DF →
// Double) UE 이름은 unrealName에 둔다. HLSL 정의는 두지 않는다(MS2b MaterialCommon.rsh의 일).
// 공급하지 않을 때의 값은 UE 템플릿과 같이 0이고 파티클 색만 1이다(결정 MD15 —
// SH/Private/MaterialTemplate.ush:665–670, 761).
//
// 행을 바꾸면 같은 머티리얼의 번역 결과가 달라진다. 번역 캐시의 키에는 이 표가 없으므로
// MaterialTranslationRuleVersion(MaterialCompiler)을 함께 올린다.
namespace rocks::material {

namespace {

constexpr MaterialContextValue
ContextValue(StringView name, StringView unrealName, MaterialPinType type,
             MaterialContextValueForm form, uint8 argumentCount, MaterialContextFeature feature,
             MaterialDomainMask domains, MaterialStageMask stages,
             MaterialCapabilityTier minimumTier, MaterialDerivative derivative,
             MaterialContextDefault defaultValue, bool hasPrevious) noexcept {
    MaterialContextValue value;
    value.name = name;
    value.unrealName = unrealName;
    value.type = type;
    value.form = form;
    value.argumentCount = argumentCount;
    value.feature = feature;
    value.domains = domains;
    value.stages = stages;
    value.minimumTier = minimumTier;
    value.derivative = derivative;
    value.defaultValue = defaultValue;
    value.hasPrevious = hasPrevious;
    return value;
}

// value가 공급하지 않을 때 argument 번호 인자를 돌려주게 한다(UE DynamicParameter·
// GetPerInstanceCustomData의 노드 기본값 — MaterialTemplate.ush:302–354, 1501–1593).
constexpr MaterialContextValue WithDefaultArgument(MaterialContextValue value,
                                                   int8 argument) noexcept {
    value.defaultArgument = argument;
    return value;
}

// value를 공급하지 않을 때, 표시 define을 켠 pass가 MaterialPass<name>을 부르게 한다(6.9절).
constexpr MaterialContextValue WithSubstitute(MaterialContextValue value, StringView define,
                                              StringView name) noexcept {
    value.substituteDefine = define;
    value.substituteName = name;
    return value;
}

// pass가 늘 채우는 고정 칸이다(alwaysSupplied — 7.3절).
constexpr MaterialContextValue AlwaysSupplied(MaterialContextValue value) noexcept {
    value.alwaysSupplied = true;
    return value;
}

constexpr MaterialContextValue ContextValues[] = {
    // UE AtmosphericLightVector.
    ContextValue("AtmosphericLightVector", "AtmosphericLightVector", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Sky,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE AtmosphericLightColor.
    ContextValue("AtmosphericLightColor", "AtmosphericLightColor", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Sky,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE CameraVector.
    ContextValue("CameraVector", "CameraVector", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE DecalColor.
    ContextValue("DecalColor", "DecalColor", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Decal,
                 ToMask(MaterialDomain::DeferredDecal), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE DecalLifetimeOpacity.
    ContextValue("DecalLifetimeOpacity", "DecalLifetimeOpacity", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Decal,
                 ToMask(MaterialDomain::DeferredDecal), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE DeltaTime.
    ContextValue("DeltaTime", "DeltaTime", MaterialPinType::Float1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE EyeAdaptation.
    ContextValue("EyeAdaptation", "EyeAdaptation", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PostProcess,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE EyeAdaptationInverse.
    ContextValue("EyeAdaptationInverse", "EyeAdaptationInverse", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::PostProcess,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE FontSignedDistanceData.
    ContextValue("FontSignedDistanceData", "FontSignedDistanceData", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::UserInterface,
                 ToMask(MaterialDomain::UserInterface), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE IsFirstPerson.
    ContextValue("IsFirstPerson", "IsFirstPerson", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::FirstPerson,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE IsOrthographic.
    ContextValue("IsOrthographic", "IsOrthographic", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE LightVector.
    ContextValue("LightVector", "LightVector", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Light,
                 ToMask(MaterialDomain::LightFunction) | ToMask(MaterialDomain::DeferredDecal),
                 MaterialPixelStage, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE LightmapUVs.
    ContextValue("LightmapUvs", "LightmapUVs", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Lightmap,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Sm5,
                 MaterialDerivative::Valid, {}, false),
    // UE MeshPaintTextureCoordinateIndex.
    ContextValue("MeshPaintTextureCoordinateIndex", "MeshPaintTextureCoordinateIndex",
                 MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::MeshPaint, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE MeshPaintTextureDescriptor.
    ContextValue("MeshPaintTextureDescriptor", "MeshPaintTextureDescriptor",
                 MaterialPinType::TextureMeshPaint, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::MeshPaint, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE ObjectBounds.
    ContextValue("ObjectBounds", "ObjectBounds", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE ObjectOrientation. UE 기본 번역기는 영역을 검사하지
    // 않는다(HLSLMaterialTranslator.cpp:11716 —
    // ini Domains는 IR 경로만 본다. 6.8절 의미 기준).
    ContextValue("ObjectOrientation", "ObjectOrientation", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ObjectRadius.
    ContextValue("ObjectRadius", "ObjectRadius", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE ParticleColor.
    ContextValue("ParticleColor", "ParticleColor", MaterialPinType::Float4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {1.0f, 1.0f, 1.0f, 1.0f}, false),
    // UE ParticleDirection.
    ContextValue("ParticleDirection", "ParticleDirection", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleMacroUV.
    ContextValue("ParticleMacroUv", "ParticleMacroUV", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ParticleMotionBlurFade.
    ContextValue("ParticleMotionBlurFade", "ParticleMotionBlurFade", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {1.0f}, false),
    // UE ParticlePositionWSAbsolute.
    ContextValue("ParticlePositionAbsolute", "ParticlePositionWSAbsolute", MaterialPinType::Double3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE ParticlePositionWSTranslated.
    ContextValue("ParticlePositionTranslated", "ParticlePositionWSTranslated",
                 MaterialPinType::Float3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Particle, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE ParticleRadius.
    ContextValue("ParticleRadius", "ParticleRadius", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleRelativeTime.
    ContextValue("ParticleRelativeTime", "ParticleRelativeTime", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleRandom.
    ContextValue("ParticleRandom", "ParticleRandom", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleSpeed.
    ContextValue("ParticleSpeed", "ParticleSpeed", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleSize.
    ContextValue("ParticleSize", "ParticleSize", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleSpriteRotation.
    ContextValue("ParticleSpriteRotation", "ParticleSpriteRotation", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleSubUVCoords0.
    ContextValue("ParticleSubUvCoords0", "ParticleSubUVCoords0", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ParticleSubUVCoords1.
    ContextValue("ParticleSubUvCoords1", "ParticleSubUVCoords1", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ParticleSubUVLerp.
    ContextValue("ParticleSubUvLerp", "ParticleSubUVLerp", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE PixelDepth.
    ContextValue("PixelDepth", "PixelDepth", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE PixelPosition.
    ContextValue("PixelPosition", "PixelPosition", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE PrecomputedAOMask.
    // 라이트맵에서 읽어 픽셀마다 다르다. UE 선언은 Derivative=Zero지만 UE 번역기는 미분을 모르는
    // 값으로 낸다(HLSLMaterialTranslator.cpp:11580–11600). 뒤의 것을 따른다.
    ContextValue("PrecomputedAoMask", "PrecomputedAOMask", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Lightmap,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Sm5,
                 MaterialDerivative::NotAware, {}, false),
    // UE PreSkinnedPosition.
    ContextValue("PreSkinnedPosition", "PreSkinnedPosition", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Skin,
                 AllMaterialDomains, MaterialVertexStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE PreSkinnedNormal.
    ContextValue("PreSkinnedNormal", "PreSkinnedNormal", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Skin,
                 AllMaterialDomains, MaterialVertexStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ReflectionVector.
    ContextValue("ReflectionVector", "ReflectionVector", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ScalarBlueNoise.
    ContextValue("ScalarBlueNoise", "ScalarBlueNoise", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 ToMask(MaterialDomain::Surface), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SphericalParticleOpacity. 입자가 아닌 메시는 물체 경계의 구로 계산한다(6.9절 MRD20).
    WithSubstitute(ContextValue("SphericalParticleOpacity", "SphericalParticleOpacity",
                                MaterialPinType::Float1, MaterialContextValueForm::Function, 1,
                                MaterialContextFeature::Particle, AllMaterialDomains,
                                MaterialPixelStage, MaterialCapabilityTier::Mobile,
                                MaterialDerivative::NotAware, {}, false),
                   "MATERIAL_PASS_HAS_OBJECT_SPHERE", "SphericalObjectOpacity"),
    // UE DecalMipmapLevel.
    ContextValue("DecalMipmapLevel", "DecalMipmapLevel", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Decal,
                 ToMask(MaterialDomain::DeferredDecal), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE DepthOfFieldFunction.
    ContextValue("DepthOfFieldFunction", "DepthOfFieldFunction", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::View,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE TwoSidedSign.
    ContextValue("TwoSidedSign", "TwoSidedSign", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE VertexColor.
    ContextValue("VertexColor", "VertexColor", MaterialPinType::Float4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE VertexNormal.
    ContextValue("VertexNormal", "VertexNormal", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {0.0f, 0.0f, 1.0f}, false),
    // UE VertexTangent.
    ContextValue("VertexTangent", "VertexTangent", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {1.0f, 0.0f, 0.0f}, false),
    // UE ViewportUV.
    ContextValue("ViewportUv", "ViewportUV", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE GetPerInstanceCustomData.
    WithDefaultArgument(ContextValue("PerInstanceCustomData", "GetPerInstanceCustomData",
                                     MaterialPinType::Float1, MaterialContextValueForm::Function, 2,
                                     MaterialContextFeature::Primitive, AllMaterialDomains,
                                     AllMaterialStages, MaterialCapabilityTier::Mobile,
                                     MaterialDerivative::Zero, {}, false),
                        1),
    // UE GetPerInstanceCustomData3Vector.
    WithDefaultArgument(
        ContextValue("PerInstanceCustomData3Vector", "GetPerInstanceCustomData3Vector",
                     MaterialPinType::Float3, MaterialContextValueForm::Function, 2,
                     MaterialContextFeature::Primitive, AllMaterialDomains, AllMaterialStages,
                     MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
        1),
    // UE GetPerInstanceFadeAmount. 공급이 없으면 1이다(흐려지지 않음 — UE 인스턴싱 없는 경로).
    ContextValue("PerInstanceFadeAmount", "GetPerInstanceFadeAmount", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {1.0f}, false),
    // UE GetPerInstanceRandom.
    ContextValue("PerInstanceRandom", "GetPerInstanceRandom", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetCloudSampleAltitude.
    ContextValue("CloudSampleAltitude", "GetCloudSampleAltitude", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Volume,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetCloudSampleAltitudeInLayer.
    ContextValue("CloudSampleAltitudeInLayer", "GetCloudSampleAltitudeInLayer",
                 MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Volume, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetCloudSampleNormAltitudeInLayer.
    ContextValue("CloudSampleNormAltitudeInLayer", "GetCloudSampleNormAltitudeInLayer",
                 MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Volume, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetCloudSampleShadowSampleDistance.
    ContextValue("CloudSampleShadowSampleDistance", "GetCloudSampleShadowSampleDistance",
                 MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Volume, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetVolumeSampleConservativeDensity.
    ContextValue("VolumeSampleConservativeDensity", "GetVolumeSampleConservativeDensity",
                 MaterialPinType::Float4, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Volume, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetCloudEmptySpaceSkippingSphereCenterWorldPosition.
    ContextValue("CloudEmptySpaceSkippingSphereCenterWorldPosition",
                 "GetCloudEmptySpaceSkippingSphereCenterWorldPosition", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Volume,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetCloudEmptySpaceSkippingSphereRadius.
    ContextValue("CloudEmptySpaceSkippingSphereRadius", "GetCloudEmptySpaceSkippingSphereRadius",
                 MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Volume, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereAerialPerspective.
    ContextValue("SkyAtmosphereAerialPerspective", "SkyAtmosphereAerialPerspective",
                 MaterialPinType::Float4, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Sky, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {0.0f, 0.0f, 0.0f, 1.0f}, false),
    // UE SkyAtmosphereDistantLightScatteredLuminance. UE는 정점에서도 받지만, 깊이를 쓰는 pass가 이
    // 값을 묶지 않아 정점 위치가 pass마다 달라지므로 픽셀에서만 받는다(Renderer 53.6절).
    ContextValue("SkyAtmosphereDistantLightScatteredLuminance",
                 "SkyAtmosphereDistantLightScatteredLuminance", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Sky,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereLightDirection.
    ContextValue("SkyAtmosphereLightDirection", "SkyAtmosphereLightDirection",
                 MaterialPinType::Float3, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Sky, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereLightDiskLuminance.
    ContextValue("SkyAtmosphereLightDiskLuminance", "SkyAtmosphereLightDiskLuminance",
                 MaterialPinType::Float3, MaterialContextValueForm::Function, 2,
                 MaterialContextFeature::Sky, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereLightIlluminance.
    ContextValue("SkyAtmosphereLightIlluminance", "SkyAtmosphereLightIlluminance",
                 MaterialPinType::Float3, MaterialContextValueForm::Function, 2,
                 MaterialContextFeature::Sky, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereLightIlluminanceOnGround.
    ContextValue("SkyAtmosphereLightIlluminanceOnGround", "SkyAtmosphereLightIlluminanceOnGround",
                 MaterialPinType::Float3, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Sky, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyAtmosphereViewLuminance.
    ContextValue("SkyAtmosphereViewLuminance", "SkyAtmosphereViewLuminance",
                 MaterialPinType::Float3, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Sky, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE SkyLightEnvMapSample. 위와 같은 까닭으로 픽셀에서만 받는다.
    ContextValue("SkyLightEnvironmentSample", "SkyLightEnvMapSample", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::Sky,
                 ToMask(MaterialDomain::Surface), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE LightmassReplace.
    ContextValue("LightBakePass", "LightmassReplace", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MeshPaintTextureReplace.
    ContextValue("MeshPaintTextureValid", "MeshPaintTextureReplace", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::MeshPaint,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE NaniteReplace.
    ContextValue("VirtualizedGeometryPass", "NaniteReplace", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ReflectionCapturePassSwitch.
    ContextValue("ReflectionCapturePass", "ReflectionCapturePassSwitch", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ShadowReplace.
    ContextValue("ShadowPass", "ShadowReplace", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE InstanceLocalBoundsHalf.
    ContextValue("InstanceLocalBoundsHalf", "InstanceLocalBoundsHalf", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE InstanceLocalBoundsFull.
    ContextValue("InstanceLocalBoundsFull", "InstanceLocalBoundsFull", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE InstanceLocalBoundsMin.
    ContextValue("InstanceLocalBoundsMin", "InstanceLocalBoundsMin", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE InstanceLocalBoundsMax.
    ContextValue("InstanceLocalBoundsMax", "InstanceLocalBoundsMax", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE ObjectLocalBoundsHalf.
    ContextValue("ObjectLocalBoundsHalf", "ObjectLocalBoundsHalf", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE ObjectLocalBoundsFull.
    ContextValue("ObjectLocalBoundsFull", "ObjectLocalBoundsFull", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE ObjectLocalBoundsMin.
    ContextValue("ObjectLocalBoundsMin", "ObjectLocalBoundsMin", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE ObjectLocalBoundsMax.
    ContextValue("ObjectLocalBoundsMax", "ObjectLocalBoundsMax", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE PreSkinnedLocalBoundsHalf.
    ContextValue("PreSkinnedLocalBoundsHalf", "PreSkinnedLocalBoundsHalf", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE PreSkinnedLocalBoundsFull.
    ContextValue("PreSkinnedLocalBoundsFull", "PreSkinnedLocalBoundsFull", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE PreSkinnedLocalBoundsMin.
    ContextValue("PreSkinnedLocalBoundsMin", "PreSkinnedLocalBoundsMin", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE PreSkinnedLocalBoundsMax.
    ContextValue("PreSkinnedLocalBoundsMax", "PreSkinnedLocalBoundsMax", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, false),
    // UE CameraViewToTranslatedWorld.
    ContextValue("CameraViewToTranslatedWorld", "CameraViewToTranslatedWorld",
                 MaterialPinType::Float4x4, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE GetInstanceToWorld.
    ContextValue("InstanceToWorld", "GetInstanceToWorld", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE GetInstanceToWorldDF.
    ContextValue("InstanceToWorldDouble", "GetInstanceToWorldDF", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE GetLocalToWorldDF.
    ContextValue("LocalToWorldDouble", "GetLocalToWorldDF", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE GetParticleToWorld.
    ContextValue("GetParticleToWorld", "GetParticleToWorld", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetPreViewTranslation.
    ContextValue("PreViewTranslation", "GetPreViewTranslation", MaterialPinType::Double3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE GetWorldToInstance.
    ContextValue("WorldToInstance", "GetWorldToInstance", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetWorldToInstanceDF.
    ContextValue("WorldToInstanceDouble", "GetWorldToInstanceDF", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetWorldToLocal.
    ContextValue("WorldToLocal", "GetWorldToLocal", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 true),
    // UE GetWorldToLocalDF.
    ContextValue("WorldToLocalDouble", "GetWorldToLocalDF", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 true),
    // UE GetWorldToParticle.
    ContextValue("GetWorldToParticle", "GetWorldToParticle", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ParticleToWorld.
    ContextValue("ParticleToWorld", "ParticleToWorld", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE TangentToWorld.
    // 보간한 법선과 탄젠트라 픽셀마다 다르다. UE 선언의 Derivative=Zero는 굽은 면에서 틀리므로
    // 옮기지 않는다.
    ContextValue("TangentToWorld", "TangentToWorld", MaterialPinType::Float3x3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE TranslatedWorldToCameraView.
    ContextValue("TranslatedWorldToCameraView", "TranslatedWorldToCameraView",
                 MaterialPinType::Float4x4, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE TranslatedWorldToView.
    ContextValue("TranslatedWorldToView", "TranslatedWorldToView", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE ViewToTranslatedWorld.
    ContextValue("ViewToTranslatedWorld", "ViewToTranslatedWorld", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE WorldToParticle.
    ContextValue("WorldToParticle", "WorldToParticle", MaterialPinType::Float4x4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE 템플릿 필드 View.GameTime(Time 노드).
    ContextValue("Time", "", MaterialPinType::Float1, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE 템플릿 필드 View.RealTime(Time 노드 IgnorePause).
    ContextValue("RealTime", "", MaterialPinType::Float1, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE 템플릿 필드 ResolvedView.WorldCameraOrigin(CameraPositionWS).
    ContextValue("CameraPosition", "", MaterialPinType::Double3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE 템플릿 필드 View.ViewSizeAndInvSize.xy.
    ContextValue("ViewSize", "", MaterialPinType::Float2, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE 템플릿 필드 View.BufferSizeAndInvSize.zw.
    ContextValue("SceneTexelSize", "", MaterialPinType::Float2, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE 템플릿 필드 Parameters.TexCoords[i].
    ContextValue("TexCoord", "", MaterialPinType::Float2, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Vertex, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, false),
    // UE 템플릿 필드 GetWorldPosition(Parameters).
    ContextValue("WorldPosition", "", MaterialPinType::Double3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Vertex, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, true),
    // UE 템플릿 필드 GetTranslatedWorldPosition(Parameters).
    ContextValue("TranslatedWorldPosition", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, true),
    // UE 템플릿 필드 GetWorldPosition_NoMaterialOffsets(Parameters).
    ContextValue("WorldPositionNoShaderOffsets", "", MaterialPinType::Double3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE 템플릿 필드 GetLocalPosition(Parameters).
    ContextValue("LocalPosition", "", MaterialPinType::Float3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Vertex, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, true),
    // UE 템플릿 필드 Parameters.WorldNormal(픽셀 단계 — 노멀 출력 뒤).
    ContextValue("PixelNormal", "", MaterialPinType::Float3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Vertex, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, false),
    // UE 템플릿 필드 Parameters.ScreenPosition.
    ContextValue("ScreenPosition", "", MaterialPinType::Float4, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, false),
    // UE 템플릿 필드 Parameters.SvPosition(TemporalSobol — Docs/Design/MaterialSystem 6.13절
    // MS2f2). 픽셀 입력이라 pass가 늘 채운다(7.3절 고정 칸).
    AlwaysSupplied(
        ContextValue("SvPosition", "", MaterialPinType::Float4, MaterialContextValueForm::Field, 0,
                     MaterialContextFeature::View, AllMaterialDomains, MaterialPixelStage,
                     MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, false)),
    // UE View.StateFrameIndexMod8(TemporalSobol — 6.13절 MS2f2).
    ContextValue("StateFrameIndexMod8", "", MaterialPinType::UInt1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE 템플릿 필드 GetObjectWorldPosition(Parameters).
    ContextValue("ObjectPosition", "", MaterialPinType::Double3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Primitive, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE 템플릿 필드 GetActorWorldPosition(Parameters).
    ContextValue("ActorPosition", "", MaterialPinType::Double3, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::DeferredDecal) |
                     ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 true),
    // UE 템플릿 필드 GetDistanceCullFade(). 공급이 없으면 1이다(흐려지지 않음).
    ContextValue("DistanceCullFade", "", MaterialPinType::Float1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::Primitive, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {1.0f}, false),
    // UE 템플릿 GetTranslatedWorldPosition_NoMaterialOffsets(Parameters)(픽셀 단계).
    ContextValue("TranslatedWorldPositionNoShaderOffsets", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE 템플릿 GetPositionInstanceSpace_NoMaterialOffsets(Parameters)(픽셀 단계).
    ContextValue("LocalPositionNoShaderOffsets", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE 템플릿 GetPositionPrimitiveSpace(Parameters)(이전 프레임 Prev).
    ContextValue("PrimitivePosition", "", MaterialPinType::Float3, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::Vertex, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Valid, {}, true),
    // UE 템플릿 GetPositionPrimitiveSpace_NoMaterialOffsets(Parameters)(픽셀 단계).
    ContextValue("PrimitivePositionNoShaderOffsets", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Vertex,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Valid, {}, false),
    // UE 템플릿 GetObjectTranslatedWorldPosition(Parameters).
    ContextValue("ObjectTranslatedPosition", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE 템플릿 GetActorTranslatedWorldPosition(Parameters)(이전 프레임 GetPrevious…).
    ContextValue("ActorTranslatedPosition", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::DeferredDecal) |
                     ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 true),
    // UE 템플릿 Parameters.UnMirrored(UnMirrorU·V — 픽셀 단계).
    ContextValue("UnMirrored", "", MaterialPinType::Float1, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::Vertex, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE ResolvedView.XRPassthroughCameraUVs[0].
    ContextValue("XrPassthroughCameraUv0", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Xr, AllMaterialDomains,
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE ResolvedView.XRPassthroughCameraUVs[1].
    ContextValue("XrPassthroughCameraUv1", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::Xr, AllMaterialDomains,
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE View.<PREV>FieldOfViewWideAngles(ViewProperty FieldOfView).
    ContextValue("ViewFieldOfView", "", MaterialPinType::Float2, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE Get<PREV>TanHalfFieldOfView().
    ContextValue("ViewTanHalfFieldOfView", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE Get<PREV>CotanHalfFieldOfView().
    ContextValue("ViewCotanHalfFieldOfView", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE Get<PREV>WorldViewOrigin(Parameters).
    ContextValue("WorldViewOrigin", "", MaterialPinType::Double3, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE View.TemporalAAParams.y.
    ContextValue("TemporalSampleCount", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.TemporalAAParams.x.
    ContextValue("TemporalSampleIndex", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.TemporalAAParams.zw.
    ContextValue("TemporalSampleOffset", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetRuntimeVirtualTextureMipLevel().x.
    ContextValue("RuntimeVirtualTextureOutputLevel", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::RuntimeVirtualTexture,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetRuntimeVirtualTextureMipLevel().zw.
    ContextValue("RuntimeVirtualTextureOutputDerivative", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::RuntimeVirtualTexture,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetRuntimeVirtualTextureMipLevel().y.
    ContextValue("RuntimeVirtualTextureMaxLevel", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::RuntimeVirtualTexture,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.PreExposure.
    ContextValue("PreExposure", "", MaterialPinType::Float1, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE View.OneOverPreExposure.
    ContextValue("OneOverPreExposure", "", MaterialPinType::Float1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE View.ResolutionFractionAndInv.x.
    ContextValue("ResolutionFraction", "", MaterialPinType::Float1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE View.ResolutionFractionAndInv.y.
    ContextValue("ResolutionFractionInverse", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.PostVolumeUserFlags.
    ContextValue("PostVolumeUserFlags", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.<PREV>FirstPersonFieldOfViewWideAngles.
    ContextValue("FirstPersonFieldOfView", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE View.<PREV>FirstPersonTanAndInvTanHalfFOV.xy.
    ContextValue("FirstPersonTanHalfFieldOfView", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE View.<PREV>FirstPersonTanAndInvTanHalfFOV.zw.
    ContextValue("FirstPersonCotanHalfFieldOfView", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, true),
    // UE View.<PREV>FirstPersonScale.
    ContextValue("FirstPersonScale", "", MaterialPinType::Float1, MaterialContextValueForm::Field,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, true),
    // UE View.NearPlane.
    ContextValue("NearPlane", "", MaterialPinType::Float1, MaterialContextValueForm::Field, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE mul(A, Parameters.TangentToWorld).
    ContextValue("TransformTangentVectorToWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE TransformTangentNormalToWorld(MaterialTemplate.ush:4225–4247 — 표면 노멀·tangent 입력의
    // tangent → world, 정규화. decal은 decal 법선 변환 — Renderer 30.5절 개정 136).
    ContextValue("TransformTangentNormalToWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE mul((float3x3)Parameters.TangentToWorld, A)(World·TranslatedWorld → Tangent).
    ContextValue("TransformWorldVectorToTangent", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Vertex,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE TransformLocalPositionTo<PREV>World.
    ContextValue("TransformLocalPositionToWorld", "", MaterialPinType::Double3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE TransformLocalVectorTo<PREV>World.
    ContextValue("TransformLocalVectorToWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Get<PREV>LocalToWorldDF(Parameters)의 translated world 곱.
    ContextValue("TransformLocalPositionToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>TranslatedWorldToCameraView(위치).
    ContextValue("TransformTranslatedWorldPositionToCamera", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>TranslatedWorldToCameraView(벡터).
    ContextValue("TransformTranslatedWorldVectorToCamera", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>TranslatedWorldToView(위치).
    ContextValue("TransformTranslatedWorldPositionToView", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>TranslatedWorldToView(벡터).
    ContextValue("TransformTranslatedWorldVectorToView", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Get<PREV>WorldToLocalDF(Parameters)(위치 — Surface·Volume).
    ContextValue("TransformTranslatedWorldPositionToLocal", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, true),
    // UE Get<PREV>WorldToLocalDF(Parameters)(벡터 — Surface·Volume).
    ContextValue("TransformTranslatedWorldVectorToLocal", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, true),
    // UE Parameters.Particle.WorldToParticle(위치 — 이전 프레임은 PrevPreViewTranslation).
    ContextValue("TransformTranslatedWorldPositionToParticle", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Parameters.Particle.WorldToParticle(벡터).
    ContextValue("TransformTranslatedWorldVectorToParticle", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetWorldToInstanceDF(Parameters)(위치 — 이전 프레임은 PrevPreViewTranslation).
    ContextValue("TransformTranslatedWorldPositionToInstance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE GetWorldToInstanceDF(Parameters)(벡터).
    ContextValue("TransformTranslatedWorldVectorToInstance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiplyDemote(A, Get<PREV>WorldToLocal(Parameters))(Surface·Volume).
    ContextValue("TransformWorldPositionToLocal", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, true),
    // UE WSMultiplyVector(A, Get<PREV>WorldToLocal(Parameters))(Surface·Volume).
    ContextValue("TransformWorldVectorToLocal", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 ToMask(MaterialDomain::Surface) | ToMask(MaterialDomain::Volume),
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware,
                 {}, true),
    // UE WSMultiplyDemote(A, GetWorldToParticle(Parameters)).
    ContextValue("TransformWorldPositionToParticle", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiplyVector(A, GetWorldToParticle(Parameters)).
    ContextValue("TransformWorldVectorToParticle", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiplyDemote(A, GetWorldToInstance(Parameters)).
    ContextValue("TransformWorldPositionToInstance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiplyVector(A, GetWorldToInstance(Parameters)).
    ContextValue("TransformWorldVectorToInstance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ResolvedView.<PREV>CameraViewToTranslatedWorld(위치).
    ContextValue("TransformCameraPositionToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>CameraViewToTranslatedWorld(벡터).
    ContextValue("TransformCameraVectorToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>ViewToTranslatedWorld(위치).
    ContextValue("TransformViewPositionToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE ResolvedView.<PREV>ViewToTranslatedWorld(벡터).
    ContextValue("TransformViewVectorToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE WSMultiply(A, GetParticleToWorld(Parameters)).
    ContextValue("TransformParticlePositionToWorld", "", MaterialPinType::Double3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiplyVector(A, GetParticleToWorld(Parameters)).
    ContextValue("TransformParticleVectorToWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE Parameters.Particle.ParticleToWorld(위치 — 이전 프레임은 PrevPreViewTranslation).
    ContextValue("TransformParticlePositionToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Parameters.Particle.ParticleToWorld(벡터).
    ContextValue("TransformParticleVectorToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Particle,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE WSMultiply(A, Get<PREV>InstanceToWorld(Parameters)).
    ContextValue("TransformInstancePositionToWorld", "", MaterialPinType::Double3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE WSMultiplyVector(A, Get<PREV>InstanceToWorld(Parameters)).
    ContextValue("TransformInstanceVectorToWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Get<PREV>InstanceToWorldDF(Parameters)(위치).
    ContextValue("TransformInstancePositionToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE Get<PREV>InstanceToWorldDF(Parameters)(벡터).
    ContextValue("TransformInstanceVectorToTranslatedWorld", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // UE GetPeriodicWorldOrigin(Scale)(MaterialTemplate.ush:1031).
    ContextValue("PeriodicWorldOrigin", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetPeriodicWorldOrigin_Pow2(Scale)(MaterialTemplate.ush:1041).
    ContextValue("PeriodicWorldOriginPow2", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE TransformTo<PREVIOUS>FirstPerson(A, alpha).
    ContextValue("TransformToFirstPerson", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::FirstPerson,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, true),
    // 조건 값: Deferred 경로 pass(RENDER_PATH_DEFERRED — 6.3절 3항).
    ContextValue("RenderPathDeferred", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // 조건 값: Forward+ 경로 pass(RENDER_PATH_FORWARD_PLUS).
    ContextValue("RenderPathForwardPlus", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // 조건 값: 형식 기능 등급 SM5 이상(Capability Tier Switch).
    ContextValue("CapabilityTierSm5", "", MaterialPinType::Bool, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // 조건 값: 형식 기능 등급 SM6.
    ContextValue("CapabilityTierSm6", "", MaterialPinType::Bool, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE GetGIReplaceState()(REFLECTIVE_SHADOW_MAP — Common.ush:2152).
    ContextValue("GlobalIlluminationPass", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetRayTracingQualitySwitch()(Common.ush:2171).
    ContextValue("RayTracingPass", "", MaterialPinType::Bool, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::View, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE GetPathTracingQualitySwitch()(Common.ush:2181).
    ContextValue("PathTracingPass", "", MaterialPinType::Bool, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::PathTracing, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {}, false),
    // UE GetPathTracingIsShadow()(PathTracingShaderUtils.ush).
    ContextValue("PathTracingShadowRay", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetPathTracingIsIndirectDiffuse().
    ContextValue("PathTracingIndirectDiffuseRay", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetPathTracingIsIndirectSpecular().
    ContextValue("PathTracingIndirectSpecularRay", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE GetPathTracingIsIndirectVolume().
    ContextValue("PathTracingIndirectVolumeRay", "", MaterialPinType::Bool,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE ComputeDecalDDX(Parameters)(MaterialTemplate.ush:1364).
    ContextValue("DecalDerivativeX", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Decal,
                 ToMask(MaterialDomain::DeferredDecal), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE ComputeDecalDDY(Parameters).
    ContextValue("DecalDerivativeY", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Decal,
                 ToMask(MaterialDomain::DeferredDecal), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetDynamicParameter(Parameters.Particle, 기본값, 번호)(HLSLMaterialTranslator.cpp:11533).
    WithDefaultArgument(ContextValue("DynamicParameter", "", MaterialPinType::Float4,
                                     MaterialContextValueForm::Function, 2,
                                     MaterialContextFeature::Particle, AllMaterialDomains,
                                     AllMaterialStages, MaterialCapabilityTier::Mobile,
                                     MaterialDerivative::Zero, {}, false),
                        0),
    // UE MaterialExpressionMainDirectionalLightIlluminance().
    ContextValue("MainDirectionalLightIlluminance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Light,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MaterialExpressionMainDirectionalLightDirection()(공급하지 않으면 (0, 0, 1)).
    ContextValue("MainDirectionalLightDirection", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Light,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {0.0f, 0.0f, 1.0f}, false),
    // UE EvaluateSpecularProfile(profile, NoV, 1, 1, 1) — 인자: profile 값, NoV(대체값 흰색 —
    // LayeredSurface 12.3절). 번역기가 slab의 profile을 F0·F90에 구울 때만 쓴다.
    ContextValue("SpecularProfileReflectance", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::Light,
                 ToMask(MaterialDomain::Surface), MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {1.0f, 1.0f, 1.0f},
                 false),
    // UE PostVolumeUserFlagTest(bit)(MaterialTemplate.ush:1198).
    ContextValue("PostProcessVolumeFlagTest", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetDistanceToNearestSurfaceGlobal(position).
    ContextValue("DistanceToNearestSurface", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::DistanceField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetDistanceFieldGradientGlobal(position)(대체값 (0, 0, 0.001)).
    ContextValue("DistanceFieldGradient", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::DistanceField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {0.0f, 0.0f, 0.001f}, false),
    // UE CalculateDistanceFieldApproxAO(position, normal, N, step, S, bias, max)(대체값 1 — 인자:
    // 위치, 노멀, (step, S, bias, max), N).
    ContextValue("DistanceFieldApproxAo", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 4, MaterialContextFeature::DistanceField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {1.0f}, false),
    // UE GetHairUV(Parameters).
    ContextValue("HairUv", "", MaterialPinType::Float2, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairDimensions(Parameters).
    ContextValue("HairDimensions", "", MaterialPinType::Float2, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairSeed(Parameters).
    ContextValue("HairSeed", "", MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairTangent(Parameters, useTangentSpace).
    ContextValue("HairTangent", "", MaterialPinType::Float3, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairRootUV(Parameters).
    ContextValue("HairRootUv", "", MaterialPinType::Float2, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairBaseColor(Parameters).
    ContextValue("HairBaseColor", "", MaterialPinType::Float3, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairRoughness(Parameters).
    ContextValue("HairRoughness", "", MaterialPinType::Float1, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairDepth(Parameters)(정점 overload는 0).
    ContextValue("HairDepth", "", MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairCoverage(Parameters).
    ContextValue("HairCoverage", "", MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairAuxilaryData(Parameters).
    ContextValue("HairAuxilaryData", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::Hair,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MaterialExpressionGetAtlasUVs(Parameters).
    ContextValue("HairAtlasUvs", "", MaterialPinType::Float2, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairGroupIndex(Parameters).
    ContextValue("HairGroupIndex", "", MaterialPinType::Float1, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairAO(Parameters).
    ContextValue("HairAo", "", MaterialPinType::Float1, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetHairClumpID(Parameters).
    ContextValue("HairClumpId", "", MaterialPinType::Float3, MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::Hair, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE GetRuntimeVirtualTextureCustomData()(RVT 출력 노드 입력 범위 — MS2d).
    ContextValue("RuntimeVirtualTextureCustomData", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 0,
                 MaterialContextFeature::RuntimeVirtualTexture, AllMaterialDomains,
                 AllMaterialStages, MaterialCapabilityTier::Mobile, MaterialDerivative::Zero, {},
                 false),
    // UE MatPhysicsField_SamplePhysicsVectorField(position, target).
    ContextValue("SamplePhysicsVectorField", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MatPhysicsField_SamplePhysicsScalarField(position, target).
    ContextValue("SamplePhysicsScalarField", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MatPhysicsField_SamplePhysicsIntegerField(position, target)(float로).
    ContextValue("SamplePhysicsIntegerField", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MatPhysicsField_EvalPhysicsVectorField(position, target).
    ContextValue("EvaluatePhysicsVectorField", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MatPhysicsField_EvalPhysicsScalarField(position, target).
    ContextValue("EvaluatePhysicsScalarField", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MatPhysicsField_EvalPhysicsIntegerField(position, target)(float로).
    ContextValue("EvaluatePhysicsIntegerField", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PhysicsField,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetSpeedTreeVertexOffset(Parameters, …)(인자: (geometry, wind, lod), (threshold, 이전
    // 프레임, extra bend 여부), extra bend).
    ContextValue("SpeedTreeVertexOffset", "", MaterialPinType::Float3,
                 MaterialContextValueForm::Function, 3, MaterialContextFeature::SpeedTree,
                 AllMaterialDomains, MaterialVertexStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetPrimitiveData(Parameters).CustomPrimitiveData의 float 하나(인자: float 번호 — Scalar
    // Parameter의 useCustomPrimitiveData, HLSLMaterialTranslator.cpp CustomPrimitiveData).
    ContextValue("CustomPrimitiveData1", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // 같은 자료의 연속 float 넷(인자: 첫 float 번호 — 36을 넘는 성분은 0, Vector Parameter).
    ContextValue("CustomPrimitiveData4", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Primitive,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.MaterialTextureMipBias(자동 view mip bias — 텍스처 샘플 lowering이 읽는다).
    ContextValue("MaterialTextureMipBias", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {}, false),
    // UE View.MaterialTextureDerivativeMultiply(명시 미분 샘플의 view mip bias 배율).
    ContextValue("MaterialTextureDerivativeMultiply", "", MaterialPinType::Float1,
                 MaterialContextValueForm::Field, 0, MaterialContextFeature::View,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::Zero, {1.0f}, false),
    // UE ScreenAlignedPosition(GetScreenPosition(Parameters)) — 화면 정렬 uv(6.10절 MS2c4).
    ContextValue("ScreenAlignedUv", "", MaterialPinType::Float2, MaterialContextValueForm::Function,
                 0, MaterialContextFeature::Scene, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE CalcScreenUVFromOffsetFraction(GetScreenPosition(Parameters), offset).
    ContextValue("ScreenUvFromOffsetFraction", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ViewportUVToBufferUV(uv)를 BufferBilinearUVMinMax로 자른 값.
    ContextValue("BufferUvFromViewportUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE CalcSceneDepth(uv).
    ContextValue("SceneDepthAt", "", MaterialPinType::Float1, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Scene, AllMaterialDomains, AllMaterialStages,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE DecodeSceneColorAndAlpharForMaterialNode(uv).
    ContextValue("SceneColorAt", "", MaterialPinType::Float4, MaterialContextValueForm::Function, 1,
                 MaterialContextFeature::Scene, AllMaterialDomains, MaterialPixelStage,
                 MaterialCapabilityTier::Mobile, MaterialDerivative::NotAware, {}, false),
    // UE MaterialExpressionSceneDepthWithoutWater(uv, fallback). 물 없는 깊이를 읽을 수 없는 pass는
    // fallback을 돌려준다(MaterialTemplate.ush:2489, 2529–2531).
    WithDefaultArgument(ContextValue("SceneDepthWithoutWaterAt", "", MaterialPinType::Float1,
                                     MaterialContextValueForm::Function, 2,
                                     MaterialContextFeature::Scene, AllMaterialDomains,
                                     MaterialPixelStage, MaterialCapabilityTier::Mobile,
                                     MaterialDerivative::NotAware, {}, false),
                        1),
    // UE GetDefaultSceneTextureUV(Parameters, id).
    ContextValue("SceneTextureDefaultUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ClampSceneTextureUV(ViewportUVToSceneTextureUV(uv, id), id).
    ContextValue("SceneTextureUvFromViewportUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ClampSceneTextureUV(uv, id).
    ContextValue("SceneTextureClampUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE SceneTextureLookup(uv, id, filtered)(모바일 MobileSceneTextureLookup — pass가 고른다).
    ContextValue("SceneTextureLookup", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 3, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE GetSceneTextureViewSize(id)(xy 크기, zw 역수).
    ContextValue("SceneTextureViewSize", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE ClampSceneTextureUV(ViewportUVToBufferUV(uv), 0).
    ContextValue("DBufferUvFromViewportUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MaterialExpressionDBufferTextureLookup(Parameters, uv, index). 공급하지 않으면 (0, 0, 0,
    // 1)이다
    // (UE는 DBuffer 없는 pass에서도 clear 값을 해독해 이 값을 낸다 —
    // DBufferDecalShared.ush:441–505,
    // 수신하지 않는 프리미티브도 같다 — MaterialTemplate.ush:3537).
    ContextValue("DBufferTextureLookup", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::Scene,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {0.0f, 0.0f, 0.0f, 1.0f}, false),
    // UE GetDefaultPathTracingBufferTextureUV(Parameters, 0).
    ContextValue("PathTracingBufferDefaultUv", "", MaterialPinType::Float2,
                 MaterialContextValueForm::Function, 0, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE MaterialExpressionPathTracingBufferTextureLookup(Parameters, uv, index).
    ContextValue("PathTracingBufferTextureLookup", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 2, MaterialContextFeature::PathTracing,
                 AllMaterialDomains, AllMaterialStages, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE NeuralTextureOutput(Parameters, viewportUv)(신경망 후처리 — MS2d3).
    ContextValue("NeuralTextureOutput", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Neural,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
    // UE NeuralBufferOutput(Parameters, bufferIndices)(신경망 후처리 — MS2d3).
    ContextValue("NeuralBufferOutput", "", MaterialPinType::Float4,
                 MaterialContextValueForm::Function, 1, MaterialContextFeature::Neural,
                 AllMaterialDomains, MaterialPixelStage, MaterialCapabilityTier::Mobile,
                 MaterialDerivative::NotAware, {}, false),
};

} // namespace

Span<const MaterialContextValue> MaterialContextValues() noexcept {
    return ContextValues;
}

const MaterialContextValue* FindMaterialContextValue(StringView name) noexcept {
    for (const MaterialContextValue& value : ContextValues) {
        if (value.name == name) {
            return &value;
        }
    }

    return nullptr;
}

} // namespace rocks::material
