#pragma once

#include "SkyCarrierRig.h"
#include "SkyCarrierSpline.h"

#include <Base/Types.h>

namespace sandbox {

// 우현 사출 레일의 한 주기다(Docs/Design/SkyCarrierDemo.ko.md "갑판 승무원과 전투기 사출").
// 전투기가 날아와 레일에 내려앉고, 승무원의 신호를 받아 사출한다. 승무원의 클립과 전투기가 같은
// 주기 시각을 쓰므로 언제 시작해도 신호와 움직임이 맞는다.

// 주기 안에서 사출하는 시각(초)이다. 승무원 클립(stage_crew.py)의 시각표와 같다.
inline constexpr double SkyCarrierCatapultSeconds = 40.0;

// 투어 한 바퀴 안의 시각(초 — 한 바퀴를 넘어도 된다)이 주기의 몇 초인지다. 한 바퀴에 네 주기가
// 들어가고, 투어의 갑판 장면에서 사출한다.
double SkyCarrierDeckSecondsAt(double lapSeconds) noexcept;

// 사출하는 전투기의 한 시점이다.
struct SkyCarrierCatapultState {
    // 항모 기준(cm)이다.
    SkyCarrierPose pose;
    // 추력과 애프터버너다.
    SkyCarrierControls controls;
    // 참이면 바퀴를 내렸다. 거짓이면 접었다.
    bool wheels = true;
};

// 주기의 deckSeconds에 전투기가 어디 있는지다. 거짓이면 멀리 떠나 보이지 않는다. 상태가 없어 같은
// 시각이면 같은 자세다.
//
// 사용 예:
//   SkyCarrierCatapultState jet;
//   if (SkyCarrierCatapultAt(SkyCarrierDeckSecondsAt(lapSeconds), jet)) { ... }
bool SkyCarrierCatapultAt(double deckSeconds, SkyCarrierCatapultState& state) noexcept;

} // namespace sandbox
