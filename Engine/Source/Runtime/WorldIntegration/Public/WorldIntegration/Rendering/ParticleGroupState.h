#pragma once

#include <WorldIntegration/Rendering/ParticleResourceState.h>

namespace rocks {

// 입자 행 자원 묶음 하나의 상태다(RenderSceneSubsystem::ParticleGroupOf — Docs/Design/Plume/
// 10-Renderers/10.21-Pu7eRenderConnection.ko.md 10.21.3절).
// - state: 묻기가 답하는 묶음(showsPrevious면 옛 묶음)의 칸이 모두 Ready면 Ready, 하나라도
//   Pending이면 Pending, 나머지(Failed가 섞임)는 Failed다. 모르는 묶음은 Pending이다.
// - showsPrevious: 바꾼 묶음의 새 칸이 아직 다 정해지지 않아(Ready나 Failed) 칸 묻기가 옛 묶음을
//   답하는 중이다.
//
// 수명: 값 타입이다.
struct ParticleGroupState {
    ParticleResourceState state = ParticleResourceState::Pending;
    bool showsPrevious = false;
};

} // namespace rocks
