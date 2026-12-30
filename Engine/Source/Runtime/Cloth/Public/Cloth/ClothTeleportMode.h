#pragma once

#include <Base/Types.h>

// 천 시뮬레이션 문맥의 teleport 모드다(Docs/Design/ClothSimulation 10.2.1절 — UE
// EClothingTeleportMode). 큰 값이 이긴다(한 프레임에 여러 요청이 겹치면 가장 큰 값).
//
// 사용 예:
//   frame.teleportMode = ClothTeleportMode::Teleport;   // 기준 본 이동을 관성 없이 따라감
//   solver.Step(frame);
namespace rocks {

enum class ClothTeleportMode : uint8 {
    // 보통 진행이다.
    None = 0,
    // 기준 공간 변화를 모두 입자에 옮긴다(관성·가상 힘 없음, 모양 유지).
    Teleport = 1,
    // 모든 활성 천을 이번 skin pose로 다시 놓는다.
    TeleportAndReset = 2,
    // TeleportAndReset에 더해 컴포넌트가 천 설정을 다시 읽는다(CX7). solver에서는
    // TeleportAndReset과 같다.
    HardReset = 3,
};

} // namespace rocks
