#pragma once

#include <AnimationGraphTools/AnimationSourceMachine.h>
#include <AnimationGraphTools/AnimationSourceNode.h>
#include <AnimationGraphTools/AnimationSourceValue.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>

namespace rocks {

// 프로그램의 번호가 문서의 어느 노드에서 왔는지다(Docs/Design/AnimationGraph 21.6절). 편집기가 도는
// 캐릭터의 상태를 그래프 위에 보일 때 쓴다. 프로그램에는 들어가지 않는다.
//
// 결과에 이어지지 않은 노드와 끈 전이는 프로그램에 없으므로 여기에도 없다. 상수 노드도 없다.
//
// 사용 예:
//   AnimationGraphSourceMap map(allocator);
//   auto compiled = CompileAnimationGraph(input, allocator, diagnostics, program, &map);
//   ...
//   if (map.program == data.programHash) {   // 도는 것이 이 문서의 프로그램이다
//       for (const AnimationTracedNode& node : trace.nodes) {
//           Highlight(map.poses[node.node], node.weight);
//       }
//   }
struct ROCKS_ANIMATIONGRAPHTOOLS_API AnimationGraphSourceMap {
    explicit AnimationGraphSourceMap(Allocator& allocator) noexcept
        : poses(allocator), blends(allocator), firstInputNames(allocator), inputNames(allocator),
          machines(allocator), states(allocator), transitions(allocator), values(allocator) {
    }

    void Clear() noexcept;

    // pose 번호가 pose인 노드의 자세 입력들이 컴파일한 때 화면에 보이던 이름이다. 순서는 프로그램의
    // 입력(AnimationPoseNode::poses)과 같다. 문서의 이름은 그 뒤에 바뀌었을 수 있다. 자세 입력의
    // 핀이 둘보다 적은 노드면 비어 있다.
    Span<const String> InputNames(uint32 pose) const noexcept;

    // 노드의 출력 핀이 내는 값의 자리다. 프로그램에 없는 핀이면 nullptr이다.
    const AnimationSourceValue* FindValue(Guid node, Name pin) const noexcept;

    // 프로그램 바이트의 해시다(AnimationGraphData::programHash).
    ContentHash program;
    // 프로그램의 pose 노드 번호 순서다.
    Array<AnimationSourceNode> poses;
    // poses와 같은 순서다. 블렌드를 재생하거나 표본으로 쓰는 노드면 AnimationGraphData::blends의
    // 번호다. 나머지는 비어 있다. 돌지 않는 노드의 블렌드를 알 때 쓴다.
    Array<Optional<uint32>> blends;
    // poses와 같은 순서다. 노드의 첫 이름이 inputNames의 몇째인지다(InputNames).
    Array<uint32> firstInputNames;
    Array<String> inputNames;
    // 프로그램의 상태 기계 번호 순서다.
    Array<AnimationSourceMachine> machines;
    // 상태 기계 순서이고, 그 안에서는 상태 기계 안의 번호 순서다. 분기점도 상태에 든다.
    Array<AnimationSourceNode> states;
    Array<AnimationSourceNode> transitions;
    // 노드의 id 순서이고, 한 노드 안에서는 핀의 순서다.
    Array<AnimationSourceValue> values;
};

} // namespace rocks
