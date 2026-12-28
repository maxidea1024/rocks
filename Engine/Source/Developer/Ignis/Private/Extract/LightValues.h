#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/Lights/LightProfileBrightness.h>
#include <World/Lights/LightUnits.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

// 광원 컴포넌트의 지금 값이다(Docs/Design/Ignis 14.8.4절 "광원"). 추출과 광원 지문(14.9.10절)이
// 같은 값을 쓴다.
struct LightValues {
    // 굽기 값이다. key·IES 테이블·source texture는 채우지 않고, 위치는 worldPosition에 있다. 밝기는
    // IES 없이 계산한 값이다(IES가 있으면 텍스처를 읽은 뒤 LightBrightness로 다시 계산한다).
    BakeLight light;
    Vec3d worldPosition;
    // 밝기를 만드는 원래 값이다. 지문은 계산한 밝기가 아니라 이 값을 쓴다(계산에 드는 지수 함수가
    // CPU마다 끝자리가 다를 수 있다).
    float intensity = 0.0f;
    LightUnits intensityUnits = LightUnits::Unitless;
    bool useIesBrightness = false;
    float iesBrightnessScale = 1.0f;
    // IES 텍스처 에셋이다(빈 값 = 없음). Directional은 런타임처럼 IES를 쓰지 않아 늘 비어 있다.
    AssetId ies;
    // rect 광원의 source texture 에셋(빈 값 = 없음)과 UV 배율·offset이다.
    AssetId sourceTexture;
    Vec2 sourceTextureScale{1.0f, 1.0f};
    Vec2 sourceTextureOffset;
    // 대기 태양 번호(0·1)다. 대기 태양이 아니면 음수다.
    int32 atmosphereSunIndex = -1;
    // directional의 우선순위다. 대기 광원이 없으면 가장 높은 것이 안개를 비춘다.
    int32 forwardShadingPriority = 0;
    // 실시간 그림자를 만드는지다. 굽지 않는 광원이 하늘에 보이는 표면을 비출 때 쓴다.
    bool castsRealTimeShadow = false;
    // 렌더 장면에 들어가는지다(보이고 World에 닿고 세기가 있다). 대기 태양을 고를 때 본다.
    bool inRenderScene = false;
    // Movable이 아니고 World에 닿는다. 거짓이면 굽기 대상이 아니다(세기는 부르는 쪽이 본다).
    bool bakeable = false;
    // 세기가 있는지다. EV는 0이나 음수도 빛을 낸다(런타임이 장면에 넣는 조건과 같다).
    bool hasIntensity = false;
    // 광원 함수 머티리얼이 있다(굽기는 쓰지 않는다).
    bool lightFunction = false;
};

BakeLightMobility ToBakeMobility(ComponentMobility mobility) noexcept;

// 장면 원점 기준 double 위치를 light의 position과 positionRemainder로 나눠 넣는다.
void SetBakeLightPosition(BakeLight& light, const Vec3d& position) noexcept;

// component가 굽기에 들어가는 광원 종류(directional·point·spot·rect)인지다. 하늘은 아니다.
bool IsBakeLightComponent(World& world, ObjectHandle component) noexcept;

// component의 값을 out에 읽는다. 오류: 굽기 광원 종류가 아니면 TypeMismatch, 객체 접근 오류.
Result<void> ReadLightValues(World& world, ObjectHandle component, LightValues& out) noexcept;

// component가 렌더러에 주는 밝기다(런타임과 같은 함수). profile은 IES 텍스처의 밝기다. 0 이상이고
// float 범위로 자른 값이다. 오류: 객체 접근 오류.
Result<float> LightBrightness(World& world, ObjectHandle component,
                              const LightProfileBrightness& profile) noexcept;

} // namespace rocks::bake_extract
