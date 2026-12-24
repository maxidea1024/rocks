#pragma once

#include "SkyCarrierRig.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <World/World.h>

namespace sandbox {

// 링 코스 끝의 도약이다(Docs/Design/SkyCarrierDemo.ko.md "도약"). 애프터버너를 켜는 순간 기체가
// 공기를 밀쳐 내는 모습을 그린다: 배경을 굴절시키며 퍼지는 파동 고리들, 기체 둘레에 잠깐 맺히는
// 수증기 원뿔, 밝아지는 화염. 기체의 움직임과 카메라는 SkyCarrierCourse.h가 정한다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierBoost {
public:
    static constexpr rocks::usize Waves = 4;

    // jet의 화염에 동적 머티리얼을 만든다. 오류: 이름 pool이 없으면 NotReady, 할당 실패.
    rocks::Result<void> SetJet(rocks::World& world, const SkyCarrierRig& jet) noexcept;

    // 파동 고리(StaticMeshComponent — SM_ShockWave_Boost) 하나를 더한다. 오류: 넷이 넘으면
    // InvalidArgument, 그 밖에는 SetJet과 같다.
    rocks::Result<void> AddWave(rocks::World& world, rocks::ObjectHandle mesh) noexcept;

    // 수증기 원뿔(StaticMeshComponent — SM_VaporCone_Boost)이다. 오류는 SetJet과 같다.
    rocks::Result<void> SetVapor(rocks::World& world, rocks::ObjectHandle mesh) noexcept;

    // 링 코스의 seconds에 맞춘다. origin은 항모의 제자리(월드 cm)다. seconds가 음수면 숨긴다.
    rocks::Result<void> Update(rocks::World& world, const rocks::Vec3d& origin,
                               double seconds) noexcept;

private:
    static constexpr rocks::usize MaxFlames = SkyCarrierRig::MaxExhausts;

    rocks::ObjectHandle waves_[Waves];
    rocks::ObjectHandle vapor_;
    rocks::ObjectHandle flames_[MaxFlames];
    rocks::usize waveCount_ = 0;
    rocks::usize flameCount_ = 0;
    rocks::Name shift_;
    rocks::Name mist_;
    rocks::Name amount_;
    rocks::Name strength_;
};

} // namespace sandbox
