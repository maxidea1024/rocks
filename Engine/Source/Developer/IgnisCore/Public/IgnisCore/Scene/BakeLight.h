#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <IgnisCore/Scene/BakeLightImage.h>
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

// IES 광원 프로필이다: 텍스처 원본 첫 채널의 float 2D 테이블(width × height, 행 우선)이다
// (Docs/Design/Ignis 14.8.4절). IG5가 방향 세기에 곱한다.
struct BakeIesProfile {
    explicit BakeIesProfile(Allocator& allocator) noexcept : values(allocator) {
    }

    uint32 width = 0;
    uint32 height = 0;
    Array<float> values;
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
    // position으로 반올림할 때 버린 나머지다(더하면 double 위치). 그림자 채널의 겹침 판정만 쓴다:
    // 원점이 달라도 같은 답이어야 한다(Docs/Design/Ignis 14.11.2절).
    Vec3 positionRemainder;
    // 광원 +X(빛이 나가는 방향)다(UE FLightData::Direction).
    Vec3 direction{1.0f, 0.0f, 0.0f};
    // 광원 +Z다(UE GPU Lightmass 광원의 Tangent — rect 면과 IES 방향).
    Vec3 tangent{0.0f, 0.0f, 1.0f};
    // 선형 색이다.
    LinearColor color = LinearColor::White();
    // 광원 컴포넌트가 렌더러에 주는 밝기다(단위 환산·IES 밝기를 넣은 LightComponent
    // ComputeLightBrightness 값 — 유한하고 0 이상, 결정 IGD70). 굽는 색은 color × brightness다.
    float brightness = 0.0f;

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
    // Stationary면 정적 그림자 채널을 받는다: castStaticShadows && (castShadows || 광원 함수 있음)
    // (UE LightComponent.cpp ReassignStationaryLightChannels). 광원 함수만 있는 광원은 castShadow가
    // 거짓이고 이 값이 참이다.
    bool usesShadowChannel = true;
    bool useAreaShadowsForStationaryLight = false;
    // 정적 그림자 거리장의 반그림자 폭이다((0, 1] — UE GetUniformPenumbraSize). 면적 그림자는
    // 1이다.
    float uniformPenumbraSize = 1.0f;

    // IES 방향 테이블이다(국소 광원만 — 없으면 빈다).
    Optional<BakeIesProfile> iesProfile;
    // rect 광원의 source texture다(없으면 빈다 — 1과 같다).
    Optional<BakeLightImage> sourceTexture;
};

} // namespace rocks
