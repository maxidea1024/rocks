#pragma once

#include "SkyCarrierSpline.h"

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

struct SkyCarrierControls;

// 강습기 조종석의 HUD와 계기판이다(Docs/Design/SkyCarrierDemo.ko.md "조종석"). 그림은 머티리얼
// M_CarrierHud·M_CarrierDisplay가 그리고(cockpit_displays.py), 여기서는 프레임마다 기체의 상태를
// 머티리얼 파라미터로 보낸다. 그래서 같은 메시를 쓰는 다른 기체의 계기는 바뀌지 않는다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierPanel {
public:
    // glass(StaticMeshComponent — SM_AssaultLifter_Glass)의 HUD 슬롯과
    // body(SM_AssaultLifter_Body)의 계기판 슬롯에 동적 머티리얼을 만든다. 빈 컴포넌트는
    // 건너뛴다(메시가 없는 콘텐츠). 오류: 이름 pool이 없으면 NotReady, 할당 실패.
    rocks::Result<void> Create(rocks::World& world, rocks::ObjectHandle glass,
                               rocks::ObjectHandle body) noexcept;

    // now는 지금 자세, around는 속도와 가속을 구할 SkyCarrierSteerStep 간격의 세 자세, ship은
    // 항모의 위치다(월드 cm). Create하지 않았으면 아무것도 하지 않는다.
    rocks::Result<void> Update(rocks::World& world, const SkyCarrierPose& now,
                               const SkyCarrierPose (&around)[3], const rocks::Vec3d& ship,
                               const SkyCarrierControls& controls) noexcept;

private:
    static constexpr rocks::usize VectorCount = 4;
    static constexpr rocks::usize ScalarCount = 9;

    // 그림을 그리는 슬롯 하나다.
    struct Screen {
        rocks::ObjectHandle mesh;
        rocks::int32 slot = 0;
    };

    Screen screens_[2];
    rocks::Name vectors_[VectorCount];
    rocks::Name scalars_[ScalarCount];
};

} // namespace sandbox
