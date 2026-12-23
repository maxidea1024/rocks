#include "BakeSkyContextValues.h"

#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_sky_context {

namespace {

using bake_material::BakeContextComponents;
using bake_material::BakeContextField;
using bake_material::BakeContextRule;
using bake_material::BakeContextSource;
using bake_material::BakeMaterialStatus;

// cube 면의 시야각(라디안)이다.
constexpr float FaceFieldOfView = 1.57079632679489661923f;

struct NamedRule {
    StringView name;
    BakeContextSource source = BakeContextSource::Constant;
    BakeContextField field = BakeContextField::None;
    // 칸마다 다른 값인가다. 인자만 칸마다 다른 값은 평가기가 넓힌다.
    bool perLane = false;
    float constant[BakeContextComponents] = {};
};

constexpr NamedRule Constant(StringView name, float x, float y = 0.0f) noexcept {
    return NamedRule{
        name, BakeContextSource::Constant, BakeContextField::None, false, {x, y, 0.0f, 0.0f}};
}

// 표본점에서 정해지는 값이다.
constexpr NamedRule Point(StringView name, BakeContextField field) noexcept {
    return NamedRule{name, BakeContextSource::Sky, field, true, {}};
}

// 카메라, 인스턴스, 광원, 인자에서만 정해지는 값이다.
constexpr NamedRule Shared(StringView name, BakeContextField field) noexcept {
    return NamedRule{name, BakeContextSource::Sky, field, false, {}};
}

// 표면 규칙과 다른 값이다. 모두 정확한 값이다.
constexpr NamedRule NamedRules[] = {
    // translated world 공간이다. world 위치와 local 위치는 표면 규칙과 같다.
    Point("TranslatedWorldPosition", BakeContextField::SkyTranslatedPosition),
    Point("TranslatedWorldPositionNoShaderOffsets", BakeContextField::SkyTranslatedPosition),
    Shared("ObjectTranslatedPosition", BakeContextField::SkyObjectTranslatedPosition),
    Shared("ActorTranslatedPosition", BakeContextField::SkyActorTranslatedPosition),
    Shared("TransformLocalPositionToTranslatedWorld", BakeContextField::SkyLocalToTranslated),
    Shared("TransformInstancePositionToTranslatedWorld", BakeContextField::SkyLocalToTranslated),
    Shared("TransformTranslatedWorldPositionToLocal", BakeContextField::SkyTranslatedToLocal),
    Shared("TransformTranslatedWorldPositionToInstance", BakeContextField::SkyTranslatedToLocal),

    // 카메라다.
    Point("CameraVector", BakeContextField::SkyCameraVector),
    Point("TwoSidedSign", BakeContextField::SkyTwoSidedSign),
    Shared("CameraPosition", BakeContextField::SkyCameraPosition),
    Shared("WorldViewOrigin", BakeContextField::SkyCameraPosition),
    Shared("PreViewTranslation", BakeContextField::SkyPreViewTranslation),
    Shared("PeriodicWorldOrigin", BakeContextField::SkyPeriodicOrigin),
    Shared("PeriodicWorldOriginPow2", BakeContextField::SkyPeriodicOrigin),
    Shared("TranslatedWorldToView", BakeContextField::SkyTranslatedToViewMatrix),
    Shared("TranslatedWorldToCameraView", BakeContextField::SkyTranslatedToViewMatrix),
    Shared("ViewToTranslatedWorld", BakeContextField::SkyViewToTranslatedMatrix),
    Shared("CameraViewToTranslatedWorld", BakeContextField::SkyViewToTranslatedMatrix),
    Shared("TransformTranslatedWorldPositionToView", BakeContextField::SkyTranslatedToView),
    Shared("TransformTranslatedWorldVectorToView", BakeContextField::SkyTranslatedToView),
    Shared("TransformTranslatedWorldPositionToCamera", BakeContextField::SkyTranslatedToView),
    Shared("TransformTranslatedWorldVectorToCamera", BakeContextField::SkyTranslatedToView),
    Shared("TransformViewPositionToTranslatedWorld", BakeContextField::SkyViewToTranslated),
    Shared("TransformViewVectorToTranslatedWorld", BakeContextField::SkyViewToTranslated),
    Shared("TransformCameraPositionToTranslatedWorld", BakeContextField::SkyViewToTranslated),
    Shared("TransformCameraVectorToTranslatedWorld", BakeContextField::SkyViewToTranslated),
    Shared("NearPlane", BakeContextField::SkyNearPlane),
    Constant("ViewFieldOfView", FaceFieldOfView, FaceFieldOfView),
    Constant("ViewTanHalfFieldOfView", 1.0f, 1.0f),
    Constant("ViewCotanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonFieldOfView", FaceFieldOfView, FaceFieldOfView),
    Constant("FirstPersonTanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonCotanHalfFieldOfView", 1.0f, 1.0f),
    Constant("FirstPersonScale", 1.0f),

    // 화면이다. 크기는 표면 규칙의 격자 한 변(cube 한 변)이고 정확한 값이다.
    Point("PixelDepth", BakeContextField::SkyPixelDepth),
    Point("ViewportUv", BakeContextField::SkyViewportUv),
    Point("PixelPosition", BakeContextField::SkyPixelPosition),
    Point("SvPosition", BakeContextField::SkySvPosition),
    Point("ScreenPosition", BakeContextField::SkyScreenPosition),
    NamedRule{"ViewSize", BakeContextSource::View, BakeContextField::ViewSize, false, {}},
    NamedRule{
        "SceneTexelSize", BakeContextSource::View, BakeContextField::SceneTexelSize, false, {}},

    // pass 표지다. capture는 반사 capture이고 원근이다.
    Constant("LightBakePass", 0.0f),
    Constant("ReflectionCapturePass", 1.0f),
    Constant("IsOrthographic", 0.0f),

    // 광원과 대기다.
    Shared("MainDirectionalLightDirection", BakeContextField::SkyMainLightDirection),
    Shared("MainDirectionalLightIlluminance", BakeContextField::SkyMainLightIlluminance),
    Shared("AtmosphericLightVector", BakeContextField::SkyAtmosphericLightVector),
    Shared("AtmosphericLightColor", BakeContextField::SkyAtmosphericLightColor),
    Shared("SkyAtmosphereLightDirection", BakeContextField::SkyAtmosphereLightDirection),
    Shared("SkyAtmosphereLightIlluminance", BakeContextField::SkyAtmosphereLightIlluminance),
    Shared("SkyAtmosphereLightIlluminanceOnGround",
           BakeContextField::SkyAtmosphereGroundIlluminance),
    Shared("SkyAtmosphereViewLuminance", BakeContextField::SkyAtmosphereViewLuminance),
    Point("SkyAtmosphereAerialPerspective", BakeContextField::SkyAtmosphereAerialPerspective),
    Shared("SkyAtmosphereDistantLightScatteredLuminance", BakeContextField::SkyDistantLight),
    // 반사 capture에는 태양 원반이 없다.
    Constant("SkyAtmosphereLightDiskLuminance", 0.0f),

    // 평가기가 CameraVector와 PixelNormal로 만든다.
    NamedRule{"ReflectionVector", BakeContextSource::Evaluator, BakeContextField::None, true, {}},
};

constexpr StringView TimeNames[] = {"Time", "RealTime", "DeltaTime"};

BakeContextRule RuleOf(StringView name, uint32 index, bool isStaticSky) noexcept {
    BakeContextRule rule = bake_material::ContextRule(index);
    for (const StringView time : TimeNames) {
        if (name == time) {
            rule.status = isStaticSky ? BakeMaterialStatus::Exact : BakeMaterialStatus::Approximate;
            return rule;
        }
    }

    for (const NamedRule& named : NamedRules) {
        if (named.name != name) {
            continue;
        }

        rule.status = BakeMaterialStatus::Exact;
        rule.source = named.source;
        rule.field = named.field;
        rule.perLane = named.perLane;
        for (uint32 component = 0; component < BakeContextComponents; ++component) {
            rule.constant[component] = named.constant[component];
        }

        break;
    }

    return rule;
}

} // namespace

} // namespace rocks::bake_sky_context

namespace rocks::bake_material {

BakeContextRule SkyContextRule(uint32 index, bool isStaticSky) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    if (index >= values.Size()) {
        return BakeContextRule{BakeMaterialStatus::Contract, false};
    }

    return bake_sky_context::RuleOf(values[index].name, index, isStaticSky);
}

} // namespace rocks::bake_material
