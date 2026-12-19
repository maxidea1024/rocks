#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <IgnisCore/Scene/BakeLightMobility.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

// 굽는 광원의 종류다(UE ELightComponentType 가운데 굽는 넷).
enum class BakeLightType : uint8 {
    Directional,
    Point,
    Spot,
    Rect,
};

// 광원 세기 단위다(UE ELightUnits와 같은 값 순서 — World LightUnits와 같다). Directional은 lux라
// 이 값을 쓰지 않는다. 환산은 IG5가 한다(Docs/Design/Ignis 7.1절).
enum class BakeLightUnits : uint8 {
    Unitless,
    Candelas,
    Lumens,
    EV,
    Nits,
};

// IES 광원 프로필이다: 텍스처 원본 첫 채널의 float 2D 테이블(width × height, 행 우선)이다
// (Docs/Design/Ignis 14.8.4절). IG5가 방향 세기에 곱한다.
struct BakeIesProfile {
    explicit BakeIesProfile(Allocator& allocator) noexcept : values(allocator) {
    }

    uint32 width = 0;
    uint32 height = 0;
    Array<float> values;
};

// IES 텍스처 에셋의 밝기 값이다(Docs/Design/Ignis 14.8.4절 — IG3d4). 광원 밝기는 Rocks
// LightComponent::ComputeLightBrightness(UE LightComponent.cpp:560–579)와 같은 식으로 IG5가 정한다:
// useIesBrightness면 brightness × iesBrightnessScale, 그리고 늘 × textureMultiplier.
struct BakeIesBrightness {
    // 에셋 brightness다(UE UTextureLightProfile::Brightness — 기본 −1, 검사하지 않는다).
    float brightness = -1.0f;
    // 에셋 textureMultiplier다(UE UTextureLightProfile::TextureMultiplier).
    float textureMultiplier = 1.0f;
};

// 굽기 장면의 광원 하나다(Docs/Design/Ignis 14.8.3절 — UE SceneExport.h FLightData·
// FPointLightData·FSpotLightData·FRectLightData·FDirectionalLightData에서 굽기에 쓰는 칸). 위치·
// 방향은 장면 원점 기준이다. 종류에 해당하지 않는 칸은 기본값으로 둔다.
//
// 예:
//   BakeLight& light = *scene.lights.TryEmplaceBack().Value();
//   light.type = BakeLightType::Rect;
//   light.sourceWidth = 64.0f;
struct BakeLight {
    LightBakeKey key;
    BakeLightType type = BakeLightType::Point;
    BakeLightMobility mobility = BakeLightMobility::Static;
    Vec3 position;
    // 광원 +X(빛이 나가는 방향)다(UE FLightData::Direction).
    Vec3 direction{1.0f, 0.0f, 0.0f};
    // 광원 +Z다(UE GPU Lightmass 광원의 Tangent — rect 면과 IES 방향).
    Vec3 tangent{0.0f, 0.0f, 1.0f};
    // 선형 색이다.
    LinearColor color = LinearColor::White();
    float intensity = 0.0f;
    BakeLightUnits intensityUnits = BakeLightUnits::Unitless;

    // 거리·크기(cm).
    float attenuationRadius = 0.0f;
    bool useInverseSquaredFalloff = true;
    float lightFalloffExponent = 8.0f;
    float sourceRadius = 0.0f;
    float softSourceRadius = 0.0f;
    float sourceLength = 0.0f;

    // 종류별(각도는 도).
    float innerConeAngle = 0.0f;
    float outerConeAngle = 44.0f;
    float sourceWidth = 0.0f;
    float sourceHeight = 0.0f;
    float barnDoorAngle = 0.0f;
    float barnDoorLength = 0.0f;
    float lightSourceAngle = 0.0f;
    float lightSourceSoftAngle = 0.0f;

    // 간접광.
    float indirectLightingIntensity = 1.0f;
    float indirectLightingSaturation = 1.0f;

    // 그림자: castShadow = castShadows && castStaticShadows(UE Lights.cpp:56).
    bool castShadow = true;
    bool useAreaShadowsForStationaryLight = false;

    // IES 방향 테이블이다(국소 광원만 — 없으면 빈다).
    Optional<BakeIesProfile> iesProfile;
    // IES 텍스처 밝기다(모든 광원 종류 — IES 텍스처가 없으면 빈다).
    Optional<BakeIesBrightness> iesBrightness;
    bool useIesBrightness = false;
    float iesBrightnessScale = 1.0f;
};

} // namespace rocks
