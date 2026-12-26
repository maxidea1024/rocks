#pragma once

#include <Core/Text/StringBuilder.h>

namespace rocks {

class StateTreeInstanceData;

// 실행 하나의 지금 모습을 여러 줄의 영어 글로 out 끝에 붙인다(UE
// FStateTreeReadOnlyExecutionContext:: GetDebugInfoString — Docs/Design/GameplayDebugger 4.2절).
// 실행 상태, tree의 전역 노드, 활성 상태와 그 task의 이름이다. 부른 에셋은 부른 상태보다 한 단계
// 안에 놓인다. 꺼진 task는 쓰지 않는다. 줄마다 끝에 줄바꿈이 있다. 할당 실패는 out.Status()로 본다.
//
//   Status: Running
//   State tree: ST_Guard
//     evaluator: Sense Enemies
//   [Combat]
//     task: Pick Target
//     [Attack]
//       task: Play Swing
//
// 읽기만 한다. 노드 콜백 안에서 불러도 된다. 스레드: data를 가진 쪽 스레드 전용이다.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   DescribeStateTree(component.InstanceData(), text);
ROCKS_STATETREE_API void DescribeStateTree(const StateTreeInstanceData& data,
                                           StringBuilderBase& out) noexcept;

} // namespace rocks
