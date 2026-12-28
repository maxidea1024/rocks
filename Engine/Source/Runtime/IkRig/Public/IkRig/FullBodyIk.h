#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <IkRig/FullBodyIkNode.h>
#include <IkRig/FullBodyIkPull.h>
#include <IkRig/FullBodyIkTuning.h>
#include <IkRig/IkSolveOutcome.h>

namespace rocks {

// SolveFullBodyIk의 workspace가 가져야 할 주소의 정렬이다(byte).
constexpr usize FullBodyIkWorkspaceAlignment = 16;

// SolveFullBodyIk에 줄 workspace의 크기다(byte).
ROCKS_IKRIG_API usize FullBodyIkWorkspaceBytes(usize nodeCount, usize goalCount) noexcept;

// 여러 목표를 함께 만족하도록 몸 전체를 움직인다(Docs/Design/IkRig 4.6절 — UE FPBIKSolver). 에셋과
// 메시 없이 FullBodyIkSolver와 같은 풀이를 한다. nodes의 자리와 회전을 푼 것으로 바꾼다. 할당하지
// 않는다.
//
// nodes는 맨 위 본과 목표의 본과 그 사이의 본이다. 다른 노드를 넣으면 그 노드는 바뀌지 않는다.
// 차례가 결과를 바꾸므로 깊이 우선으로 늘어놓고 형제의 차례도 늘 같게 한다. 각도 제한과 선호 각도는
// 받은 자세의 관절에서 잰다. 모든 값이 유한해야 한다. 아니거나 푼 자리가 너무 멀면 Rejected이고
// nodes는 그대로다. 모든 목표가 이미 제자리면 Unchanged다.
//
// workspace는 FullBodyIkWorkspaceBytes보다 짧지 않고 FullBodyIkWorkspaceAlignment로 정렬한
// 메모리다. 내용은 부르는 사이에 이어지지 않는다.
//
// 사용 예(골반 0번에서 이어진 두 손을 함께 끈다):
//   FullBodyIkPull pulls[] = {{.node = leftHand, .position = left, .rotation = leftRotation},
//                             {.node = rightHand, .position = right, .rotation = rightRotation}};
//   const IkSolveOutcome outcome = SolveFullBodyIk({}, nodes, pulls, workspace);
ROCKS_IKRIG_API IkSolveOutcome SolveFullBodyIk(const FullBodyIkTuning& tuning,
                                               Span<FullBodyIkNode> nodes,
                                               Span<const FullBodyIkPull> goals,
                                               Span<uint8> workspace) noexcept;

} // namespace rocks
