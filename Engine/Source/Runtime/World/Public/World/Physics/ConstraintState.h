#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// constraint 실행 상태다(PhysicsScene::ReadConstraint — Docs/Design/PhysicsModule 8.2·8.4절).
//
// attached가 거짓이면 Jolt 구속이 없다(쓰던 body가 지워졌다 — 8.3절, 각도·힘은 0). 각도는 자식
// frame의 부모 frame 기준 상대 회전을 축마다 비튼 각이다(UE GetCurrentTwist·Swing1·Swing2 — 라디안,
// ChaosEngineInterface.cpp:1681–1701; UE 컴포넌트는 도로 바꿔 돌려준다).
//
// broken은 끊김 문턱을 넘어 끊겼는지다(UE IsBroken — 끊긴 constraint는 작용하지 않는다).
// linearForce(kg·cm/s²)·angularTorque(kg·cm²/s²)는 마지막으로 푼 고정 스텝에서 구속이 자식 body에
// 준 힘·토크다(월드 축 — 매단 무게면 위쪽 m·g). UE GetConstraintForce와 방향·공간은 같지만 UE는
// 힘 × 스텝 길이(충격량 — 프레임율에 따라 바뀐다)를 돌려주고 Rocks는 힘이다(8.7절 PMD29). 토크는 각
// 구속 부분만이다(선형 구속의 팔 토크는 넣지 않는다 — UE). 잠든 constraint는 마지막 값을, 끊긴
// constraint는 끊긴 스텝의 값을 둔다.
struct ConstraintState {
    bool attached = false;
    bool broken = false;
    Vec3d linearForce = Vec3d::Zero();
    Vec3d angularTorque = Vec3d::Zero();
    double twistRadians = 0.0;
    double swing1Radians = 0.0;
    double swing2Radians = 0.0;
};

} // namespace rocks
