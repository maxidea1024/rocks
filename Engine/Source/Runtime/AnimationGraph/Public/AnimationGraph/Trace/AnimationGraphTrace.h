#pragma once

#include <AnimationGraph/Trace/AnimationTracedGraph.h>
#include <AnimationGraph/Trace/AnimationTracedMachine.h>
#include <AnimationGraph/Trace/AnimationTracedNode.h>
#include <AnimationGraph/Trace/AnimationTracedPlayback.h>
#include <AnimationGraph/Trace/AnimationTracedState.h>
#include <AnimationGraph/Trace/AnimationTracedTransition.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 애니메이션 그래프의 실행 상태를 모은 것이다(Docs/Design/AnimationGraph 20.3절). 진단 글, 디버거,
// 편집기의 실행 표시가 읽는다. AnimationGraphInstance::CollectTrace가 채운다.
//
// 사용 예:
//   AnimationGraphTrace trace(allocator);   // 두고 다시 쓴다
//   if (auto collected = instance.CollectTrace(trace); !collected) { return collected; }
//   for (const AnimationTracedPlayback& playback : trace.playbacks) {
//       const AnimationTracedNode& node = trace.nodes[playback.node];
//       ShowPlayback(trace.graphs[node.graph], playback);
//   }
struct ROCKS_ANIMATIONGRAPH_API AnimationGraphTrace {
    explicit AnimationGraphTrace(Allocator& allocator) noexcept
        : graphs(allocator), nodes(allocator), playbacks(allocator), machines(allocator),
          states(allocator), transitions(allocator), steps(allocator) {
    }

    void Clear() noexcept;

    // graphs[graph]의 프로그램에서 번호가 node인 노드다. 마지막 갱신에 돌지 않았으면 nullptr이다.
    const AnimationTracedNode* FindNode(uint32 graph, uint32 node) const noexcept;

    // 도는 그래프다. 부른 그래프가 불린 그래프보다 앞에 있고, 첫 원소가 주 그래프다.
    Array<AnimationTracedGraph> graphs;
    // 마지막 갱신이 실패했다. 갱신한 적이 없으면 거짓이다.
    bool updateFailed = false;

    // 아래는 갱신한 적이 없거나 마지막 갱신이 실패했으면 비어 있다.
    // 그래프 순서이고, 그래프 안에서는 노드의 번호 순서다.
    Array<AnimationTracedNode> nodes;
    // 진행한 순서다.
    Array<AnimationTracedPlayback> playbacks;
    Array<AnimationTracedMachine> machines;
    // 상태 기계 순서이고, 그 안에서는 상태의 순서다.
    Array<AnimationTracedState> states;
    // 상태 기계 순서이고, 그 안에서는 시작한 순서다.
    Array<AnimationTracedTransition> transitions;
    // 지나온 전이다. 상태 기계 안의 번호이고 지나온 순서다. transitions와 machines가 범위를 갖는다.
    Array<uint32> steps;
};

} // namespace rocks
