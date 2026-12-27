#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class CurveSet;

// 후처리 그래프가 고칠 자세다(Docs/Design/AnimationGraph 19.9절). 주 그래프로 도는 인스턴스의
// InputPose 노드가 이것을 낸다.
//
// 사용 예:
//   AnimationGraphEvaluation options;
//   options.input = AnimationGraphInput{local, &curves};
//   if (auto evaluated = instance.Evaluate(required, pose, curves, options); !evaluated) { ... }
//
// 수명: Evaluate가 돌아올 때까지 유효해야 한다.
struct AnimationGraphInput {
    // 연결의 본마다 하나다. 평가할 본 말고는 읽지 않는다. 비어 있으면 참조 pose다.
    Span<const Transform3f> local;
    // 없으면 빈 커브다.
    const CurveSet* curves = nullptr;
};

} // namespace rocks
