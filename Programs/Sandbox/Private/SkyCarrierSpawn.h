#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AssetManager;
class World;

} // namespace rocks

// 공중 항모 데모의 맵을 채우는 코드가 함께 쓰는 배치 함수다(SkyCarrierShowcase.cpp,
// SkyCarrierTunnelScene.cpp). 스레드: World의 게임 스레드 전용이다.
namespace sandbox::sky_carrier {

rocks::Result<void> Fail(rocks::ErrorCode code) noexcept;

// 로직 경로의 에셋이다. 없으면 Error 로그를 남기고 null id다(그 자리를 비운다).
rocks::AssetId FindAsset(const rocks::AssetManager& manager, rocks::StringView path) noexcept;

rocks::Transform Placed(const rocks::Vec3d& location,
                        const rocks::Rotator<double>& rotation = rocks::Rotator<double>(),
                        double scale = 1.0) noexcept;

rocks::Result<rocks::ObjectHandle> RootOf(rocks::World& world, rocks::ObjectHandle actor) noexcept;

// 움직이는 부품 하나를 둔다. parent가 있으면 at은 부모 기준이고 거기에 붙인다. 충돌은 끈다(게임
// 판정이 없는 장면이고 선체 메시가 크다). 메시가 없으면(null) 아무것도 두지 않고 null root다.
// rate가 0이 아니면 RotatingMovementComponent로 돌린다.
//
// 사용 예:
//   auto fan = SpawnPart(world, FindAsset(manager, FanPath), Placed({0.0, 2700.0, 0.0}), duct,
//                        rocks::Rotator<double>(0.0, 340.0, 0.0));
rocks::Result<rocks::ObjectHandle>
SpawnPart(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
          rocks::ObjectHandle parent = {},
          const rocks::Rotator<double>& rate = rocks::Rotator<double>()) noexcept;

// 움직이지 않는 부품 하나를 둔다. 둔 뒤에는 자리와 메시를 바꾸지 못한다. 렌더러는 이런 물체의
// 점광원과 면 광원 그림자를 한 번 그려 보관하고, 움직일 수 있는 물체의 그림자는 프레임마다 다시
// 그린다. 충돌은 끈다. 메시가 없으면(null) 아무것도 두지 않고 null root다.
rocks::Result<rocks::ObjectHandle> SpawnFixedPart(rocks::World& world, rocks::AssetId mesh,
                                                  const rocks::Transform& at) noexcept;

// 그림자 없는 점광원이다. 색, 광도(cd), 비추는 반지름과 광원의 반지름(cm)이다.
struct Lamp {
    rocks::LinearColor color;
    float candelas = 0.0f;
    float radius = 0.0f;
    float sourceRadius = 0.0f;
};

// 움직이는 점광원 하나를 두고 그 root를 돌려준다. parent가 있으면 at은 부모 기준이고 거기에 붙인다.
rocks::Result<rocks::ObjectHandle> SpawnLamp(rocks::World& world, const Lamp& lamp,
                                             const rocks::Vec3d& at,
                                             rocks::ObjectHandle parent = {}) noexcept;

} // namespace sandbox::sky_carrier
