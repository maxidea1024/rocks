#pragma once

#include <Core/Result.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AssetManager;
class World;

} // namespace rocks

// 갑판 승무원 셋을 세운다(Docs/Design/SkyCarrierDemo.ko.md "갑판 승무원과 전투기 사출"). 메시
// 하나를 함께 쓰고 역할마다 재질과 클립이 다르다. 스레드: World의 게임 스레드 전용이다.
namespace sandbox::sky_carrier {

// 셋을 ship(항모의 root)에 붙이고 motion(SkyCarrierMotion)에 맡긴다: 클립의 위치는 motion이
// 프레임마다 전투기와 같은 시각에서 정한다. 메시나 클립이 없으면 Error 로그를 남기고 그 사람을
// 비운다. 오류: 액터·컴포넌트를 만들지 못하면 그 오류.
rocks::Result<void> SpawnCrew(rocks::World& world, const rocks::AssetManager& manager,
                              rocks::ObjectHandle ship, rocks::ObjectHandle motion) noexcept;

} // namespace sandbox::sky_carrier
