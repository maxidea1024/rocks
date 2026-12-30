# 2. 용어

## 2.1 이름

| 한국어 | 코드 | 뜻 | UE 5.8 |
|---|---|---|---|
| 애니메이션 그래프 | `AnimationGraph` | 에셋 | `UAnimBlueprint`의 AnimGraph |
| 프로그램 | `AnimationGraphProgram` | 컴파일한 읽기 전용 자료 | `UAnimBlueprintGeneratedClass`의 구운 자료 |
| 인스턴스 | `AnimationGraphInstance` | 캐릭터 하나의 실행 상태 | `UAnimInstance`, `FAnimInstanceProxy` |
| 파라미터 | `AnimationGraphParameter` | 게임 코드가 주는 값 | Animation Blueprint의 변수 |
| pose 노드 | `AnimationPoseNode` | pose를 만들거나 바꾸는 노드 | `FAnimNode_Base` |
| 값 노드 | `AnimationValueNode` | 수나 참·거짓을 계산하는 노드 | 노출한 핀에 이은 Blueprint 식 |
| 재생 노드 | `AnimationPlayerNode` | 시간을 가진 pose 노드(클립, 블렌드) | `FAnimNode_AssetPlayerBase` |
| 상태 기계 | `AnimationStateMachine` | 상태와 전이를 가진 pose 노드 | `FAnimNode_StateMachine` |
| 상태 | `AnimationState` | 상태 기계 안의 자세 하나 | `FBakedAnimationState` |
| 전이 | `AnimationTransition` | 한 상태에서 다른 상태로 가는 길 | `FAnimationTransitionBetweenStates` |
| 전이 조건 | `condition` | 전이할 수 있는지를 정하는 값 그래프 | Transition Rule |
| 분기점 | `AnimationJunction` | 자세가 없고 조건만 있는 갈림길 | Conduit |
| 상태 별칭 | `AnimationStateAlias` | 여러 상태에서 나가는 전이를 한 번에 그리는 표시 | State Alias |
| 전이 요청 | `AnimationTransitionRequest` | 게임 코드가 이름으로 남기는 한 번짜리 신호 | Transition Event |
| 동기 그룹 | `AnimationSyncGroup` | 시간을 맞출 재생들의 묶음 | Sync Group |
| 이끄는 재생 | `leader` | 그룹의 시간을 정하는 재생 | Leader |
| 누적 가중 | `weight` | 뿌리까지 곱한 노드의 비율 | Final Blend Weight |
| 비활성 | `isInactive` | 사라지는 중인 가지. 가중과 별개다 | `FAnimationUpdateContext::AsInactive` |
| 입력 pose | `AnimationGraphInput` | 부르는 쪽이 그래프에 주는 pose | Linked Input Pose |

## 2.2 헷갈리기 쉬운 말

| 말 | 겹치는 것 | 규칙 |
|---|---|---|
| 상태 기계 | [StateTree](../StateTree/README.ko.md) | StateTree는 게임 로직을 고르는 트리다. 이 문서의 것은 자세만 고른다. 코드 이름에 늘 `Animation`을 붙인다 |
| 전이 | 컴포지션이 다음 구간으로 넘어가는 것 | 이 문서의 전이는 상태 사이의 것만 뜻한다 |
| 활성 | 컴포지션 2.2절의 재생이 활성인지 | 여기서는 "비활성"만 쓰고, 사라지는 중인 가지를 뜻한다 |
| 블렌드 | `AnimationBlend` 에셋 | 에셋은 "애니메이션 블렌드", 계산은 "섞기"라고 쓴다 |
| 이끄는 재생 | 블렌드 안의 "이끄는 표본" | 그룹은 재생끼리, 블렌드는 표본끼리다 |
| 인스턴스 | 컴포지션의 재생 하나 | 여기서는 그래프의 실행 상태만 뜻한다 |
| 이벤트 | 클립 이벤트, 전이 요청 | 클립에서 나오는 것은 "클립 이벤트", 게임 코드가 넣는 것은 "전이 요청"이다 |
