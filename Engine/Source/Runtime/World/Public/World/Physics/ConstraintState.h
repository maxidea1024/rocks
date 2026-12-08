#pragma once

namespace rocks {

// constraint 실행 상태다(PhysicsScene::ReadConstraint — Docs/Design/PhysicsModule 8.2절).
//
// attached가 거짓이면 Jolt 구속이 없다(쓰던 body가 지워졌다 — 8.3절, 각도는 0). 각도는 자식 frame의
// 부모 frame 기준 상대 회전을 축마다 비튼 각이다(UE GetCurrentTwist·Swing1·Swing2 — 라디안,
// ChaosEngineInterface.cpp:1681–1701; UE 컴포넌트는 도로 바꿔 돌려준다).
struct ConstraintState {
    bool attached = false;
    double twistRadians = 0.0;
    double swing1Radians = 0.0;
    double swing2Radians = 0.0;
};

} // namespace rocks
