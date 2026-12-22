#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeLight.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <World/SceneComponent.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

// 광원 컴포넌트의 지금 값이다(Docs/Design/Ignis 14.8.4절 "광원"). 추출과 광원 지문(14.9.10절)이
// 같은 값을 쓴다.
struct LightValues {
    // 굽기 값이다. key·IES 테이블·밝기는 채우지 않고, 위치는 worldPosition에 있다.
    BakeLight light;
    Vec3d worldPosition;
    // IES 텍스처 에셋이다(빈 값 = 없음).
    AssetId ies;
    // IES 방향 테이블을 담는지다(국소 광원만 — Directional은 밝기만).
    bool iesTable = false;
    // Movable이 아니고 World에 닿는다. 거짓이면 굽기 대상이 아니다(세기는 부르는 쪽이 본다).
    bool bakeable = false;
    // 광원 함수 머티리얼이 있다(굽기는 쓰지 않는다).
    bool lightFunction = false;
};

BakeLightMobility ToBakeMobility(ComponentMobility mobility) noexcept;

// component가 굽기에 들어가는 광원 종류(directional·point·spot·rect)인지다. 하늘은 아니다.
bool IsBakeLightComponent(World& world, ObjectHandle component) noexcept;

// component의 값을 out에 읽는다. 오류: 굽기 광원 종류가 아니면 TypeMismatch, 객체 접근 오류.
Result<void> ReadLightValues(World& world, ObjectHandle component, LightValues& out) noexcept;

} // namespace rocks::bake_extract
