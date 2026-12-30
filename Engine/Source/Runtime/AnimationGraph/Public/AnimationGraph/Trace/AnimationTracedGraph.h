#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationGraphBinding;

// 부른 그래프가 없다(AnimationTracedGraph::caller).
inline constexpr uint32 NoTracedAnimationGraph = NumericLimits<uint32>::Max();

// 도는 그래프 하나다(AnimationGraphTrace::graphs).
struct AnimationTracedGraph {
    // 부르는 노드의 이름을 이은 경로다. 주 그래프면 비어 있거나 인스턴스의 경로다.
    Name path;
    // 인스턴스의 다음 갱신, SetLayer, Reset까지 유효하다.
    const AnimationGraphBinding* binding = nullptr;
    // 다음 갱신을 시작할 때 이 레이어를 대신할 그래프다. 없으면 nullptr이다. 수명은 binding과 같다.
    const AnimationGraphBinding* next = nullptr;
    // 이 그래프를 부른 그래프의 번호(graphs)와 그 안의 부르는 노드의 번호다. 주 그래프면
    // NoTracedAnimationGraph다.
    uint32 caller = NoTracedAnimationGraph;
    uint32 callerNode = 0;
    // AnimationGraphTrace::nodes에서 이 그래프의 노드가 있는 범위다.
    uint32 firstNode = 0;
    uint32 nodeCount = 0;
};

} // namespace rocks
