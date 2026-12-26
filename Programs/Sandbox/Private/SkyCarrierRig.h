#pragma once

#include "SkyCarrierLayout.h"
#include "SkyCarrierSpline.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

// 기체의 움직이는 부품이다(Docs/Design/SkyCarrierDemo.ko.md "움직이는 기체"). 부품의 축과 부모는
// SkyCarrierLayout.h의 표(Blender 단계가 만든다)이고, 여기서는 채널 값(0–1, 조종면은 -1–1)을 정하고
// 부품을 돌린다.

// 채널 값과 추력(0–1)이다. 처음 값은 바퀴를 내리고 문을 닫은 채 날개를 편 자세다.
struct SkyCarrierControls {
    float values[static_cast<rocks::usize>(SkyCarrierChannel::Count)] = {};
    float throttle = 0.7f;
    // 애프터버너의 세기다: 화염과 아지랑이가 길고 굵어진다.
    float burner = 0.0f;

    float& operator[](SkyCarrierChannel channel) noexcept {
        return values[static_cast<rocks::usize>(channel)];
    }

    float operator[](SkyCarrierChannel channel) const noexcept {
        return values[static_cast<rocks::usize>(channel)];
    }
};

enum class SkyCarrierAirframe : rocks::uint8 {
    // 움직이는 부품이 없다(드론).
    Fixed,
    Fighter,
    Lifter
};

// 조종면을 정할 때 앞뒤 자세를 재는 간격(초)이다.
inline constexpr double SkyCarrierSteerStep = 0.2;

// 비행 중인 기체의 조종면과 추력이다. around는 SkyCarrierSteerStep 전, 지금, 그만큼 뒤의 자세다:
// 구르는 만큼 도움날개가, 기수를 드는 만큼 승강타가, 도는 만큼 방향타가 꺾이고 느리면 플랩이
// 내려온다. seconds와 seed는 기류에 맞서는 잔떨림의 시각과 기체 번호다. 강습기는 바퀴를 접은
// 상태다. 상태가 없어 같은 입력이면 같은 값이다.
SkyCarrierControls SkyCarrierSteer(SkyCarrierAirframe airframe, const SkyCarrierPose (&around)[3],
                                   double seconds, rocks::uint32 seed) noexcept;

// 이함 구간의 순서를 controls에 덮어쓴다: 뒷문을 닫고 날개를 펴고 조종면을 점검한 뒤 떠오르며
// 바퀴를 접고 문을 닫는다. height는 바퀴가 갑판에서 떨어진 높이(cm)다.
void SkyCarrierLaunchControls(double seconds, double height, SkyCarrierControls& controls) noexcept;

// 갑판에 세운 강습기가 뒷문을 여닫는 자세다. 투어의 갑판 장면(lapSeconds)에 열린다.
SkyCarrierControls SkyCarrierParkedControls(double lapSeconds) noexcept;

// 기체 하나의 부품 컴포넌트들이다. 부품은 스폰한 쪽이 표의 순서로 붙이고 채운다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierRig {
public:
    static constexpr rocks::usize MaxJoints = 32;
    static constexpr rocks::usize MaxRams = 8;
    static constexpr rocks::usize MaxExhausts = 8;

    rocks::ObjectHandle root;
    // 캐노피와 창(강습기는 HUD도)이다. 유리가 없는 기체는 비어 있다.
    rocks::ObjectHandle glass;
    SkyCarrierAirframe airframe = SkyCarrierAirframe::Fixed;
    rocks::ObjectHandle joints[MaxJoints];
    rocks::ObjectHandle sleeves[MaxRams];
    rocks::ObjectHandle rods[MaxRams];
    // 추력에 따라 길이가 변하는 화염·아지랑이와 그 배율이다.
    rocks::ObjectHandle exhausts[MaxExhausts];
    rocks::Vec3d exhaustScales[MaxExhausts];
    rocks::usize exhaustCount = 0;

    // controls대로 부품을 돌린다. 달라진 것만 옮긴다. 오류: 컴포넌트가 사라졌으면 NotFound 등.
    rocks::Result<void> Apply(rocks::World& world, const SkyCarrierControls& controls) noexcept;

private:
    float applied_[MaxJoints] = {};
    float throttle_ = 0.0f;
    float burner_ = 0.0f;
    bool placed_ = false;
};

} // namespace sandbox
