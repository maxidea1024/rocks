#pragma once

#include <AnimationGraph/AnimationGraphInput.h>
#include <AnimationGraph/AnimationNodeInputs.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 평가 하나의 선택이다(AnimationGraphInstance::Evaluate — Docs/Design/AnimationGraph 15.8절).
struct AnimationGraphEvaluation {
    // 관성 노드가 순간 이동을 알아내는 데 쓴다. root motion을 적용한 뒤의 위치다.
    Transform componentToWorld = Transform::Identity();
    // 컴포넌트의 Actor가 붙어 있는 Actor다. 붙어 있지 않으면 비어 있다.
    ObjectHandle attachParent;
    // root 본이 한 프레임에 이보다 멀리(cm) 옮겨지면 순간 이동으로 본다. 0 이하면 보지 않는다.
    float teleportDistance = 0.0f;
    // 거짓이면 애니메이션 커브를 구하지 않는다. 결과의 커브는 비어 있고 PoseCurve는 0이다.
    bool evaluatesCurves = true;
    // InputPose 노드가 낼 자세다. 후처리 그래프로 쓸 때만 준다.
    AnimationGraphInput input;
    // 컴포넌트가 노드에 주는 값이다. 불린 그래프와 레이어의 노드도 같은 것을 본다. 포인터는 이 평가
    // 동안만 유효하다. AnimationGraphInstance::UsesInputs가 거짓이면 모으지 않아도 된다.
    AnimationNodeInputs inputs;
    // 자세를 물어보기만 한다. 관성을 뺀 자세를 주고, 다음 갱신과 평가를 바꾸지 않는다.
    bool isQuery = false;
};

} // namespace rocks
