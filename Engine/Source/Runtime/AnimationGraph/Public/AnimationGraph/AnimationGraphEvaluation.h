#pragma once

#include <AnimationGraph/AnimationGraphInput.h>
#include <AnimationGraph/AnimationNodeInputs.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationAttributeBlendModeTable;
class CollisionQuery;

// 평가 하나의 선택이다(AnimationGraphInstance::Evaluate — Docs/Design/AnimationGraph 15.8절).
struct AnimationGraphEvaluation {
    // 관성 노드가 순간 이동을 알아내는 데 쓴다. root motion을 적용한 뒤의 위치다.
    Transform componentToWorld = Transform::Identity();
    // 컴포넌트의 Actor가 붙어 있는 Actor다. 붙어 있지 않으면 비어 있다.
    ObjectHandle attachParent;
    // root 본이 한 프레임에 이보다 멀리(cm) 옮겨지면 순간 이동으로 본다. 0 이하면 보지 않는다.
    // 물어볼 때도 준다. 순간 이동한 뒤의 답이 곧 할 평가와 같아야 한다.
    float teleportDistance = 0.0f;
    // 거짓이면 애니메이션 커브를 구하지 않는다. 결과의 커브는 비어 있고 PoseCurve는 0이다.
    // 속성은 그대로 구한다.
    bool evaluatesCurves = true;
    // 애니메이션 속성을 섞는 방식이다. nullptr이면 모두 Blend다. 평가하는 동안만 유효하다.
    const AnimationAttributeBlendModeTable* attributeModes = nullptr;
    // InputPose 노드가 낼 자세다. 후처리 그래프로 쓸 때만 준다.
    AnimationGraphInput input;
    // 컴포넌트가 노드에 주는 값이다. 불린 그래프와 레이어의 노드도 같은 것을 본다. 포인터는 이 평가
    // 동안만 유효하다. AnimationGraphInstance::UsesInputs가 거짓이면 모으지 않아도 된다.
    AnimationNodeInputs inputs;
    // 자세를 물어보기만 한다. 관성을 뺀 자세를 주고, 다음 갱신과 평가를 바꾸지 않는다.
    bool isQuery = false;
    // 물어볼 때, 화면에 나갈 평가가 계산하는 본이다(RequiredBones::Evaluate의 목록). 물은 본은 더
    // 많을 수 있다. 다른 본을 읽는 노드가 화면과 같은 입력으로 답하는 데 쓴다. 비면 물은 본과 같다.
    // 평가하는 동안만 유효하다.
    Span<const uint16> shownBones;
    // World의 충돌을 묻는 상대다(Docs/Design/ControlRig 17.1절). 없으면 노드는 닿지 않은 것으로
    // 본다. 평가하는 동안만 유효하다. 노드는 게임 스레드에서만 묻는다.
    const CollisionQuery* collision = nullptr;
};

} // namespace rocks
