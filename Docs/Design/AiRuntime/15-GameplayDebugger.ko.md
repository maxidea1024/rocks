# AI 런타임 — 15. 게임플레이 디버거 항목(AI9)

[목차](README.ko.md)

## 15.1 범위

[게임플레이 디버거](../GameplayDebugger/README.ko.md)에 AI의 상태를 보이는 항목을 올린다. 디버거의 본체(대상, 키, 화면)는 그 문서가 맡고, 여기는 항목이 보이는 내용만 정한다.

| 항목 | 단계 | 자리 | 처음 상태 | 대상 | UE |
|---|---|---|---|---|---|
| `AI` | GD3 | 1 | 켜짐 | 없어도 된다 | `FGameplayDebuggerCategory_AI` |
| `BehaviorTree` | GD3 | 2 | 켜짐 | 필요 | `FGameplayDebuggerCategory_BehaviorTree` |
| `Perception` | GD3 | 빈 자리 | 꺼짐 | 필요 | `FGameplayDebuggerCategory_Perception` |
| `PerceptionSystem` | GD3 | 빈 자리 | 꺼짐 | 없어도 된다 | `FGameplayDebuggerCategory_PerceptionSystem` |
| `EQS` | GD4 | 빈 자리 | 꺼짐 | 필요 | `FGameplayDebuggerCategory_EQS` |

자리와 처음 상태는 UE와 같다(`AIModule.cpp:79–85`). navmesh 항목은 내비게이션 모듈이 올린다(GD5).

파일은 `Ai/Private/Debugger/`에 항목마다 하나씩 두고, `AiModule.cpp`의 `Startup`이 `GameplayDebuggerCategoryOffer`로 올린다. `Ai`는 `GameplayDebugger`에 비공개로 기댄다.

## 15.2 항목이 쓰는 새 함수

값을 가진 쪽이 자기 상태를 설명한다. 항목은 그것을 모아 색을 입힌다.

| 함수 | 모듈 | 하는 일 | UE |
|---|---|---|---|
| `PathFollowingComponent::ReachTest()` | Gameplay | 지금 도착 판정의 값 셋(방향의 dot, 수평 거리, 높이 차)과 각각 닿지 못했는지. 이동 중이 아니면 비었다 | `DebugReachTest` |
| `BrainComponent::DescribeLogic(String&)` | Gameplay | 판단의 상태를 여러 줄의 글로 붙인다. 기본은 아무것도 붙이지 않는다 | `GetDebugInfoString` |
| `NavigationSystem::AgentNameFor(agent)` | World | 그 agent가 쓰는 navmesh의 이름(World의 이름 풀). 기본 구현은 None | `GetNavDataForProps` → `GetConfig().Name` |
| `NavigationSystem::PolyOutline(agentIndex, poly, vertices)` | World | 다각형 둘레의 점과 area 색. 기본 구현은 `NotReady` | `GetPolyVerts`, `GetAreaIDColor` |
| `AiSense::DescribeTo(report)` | Ai | 감각의 상태 한 줄. 기본은 감각의 이름 | `UAISense::DescribeSelfToGameplayDebugger` |
| `AiSenseConfig::DescribeTo(name, component, report)` | Ai | 설정의 글과 도형. 파생 설정이 같은 이름으로 다시 정한다 | `UAISenseConfig::DescribeSelfToGameplayDebugger` |

- 이름을 글로 바꿀 때는 `World/ObjectName.h`의 `AppendNameText`를 쓴다.
- 슬롯 그룹을 모를 때는 `SkeletalMeshComponent::ActiveAnimationComposition(Name())`으로 찾는다. None이면 모든 그룹에서 가장 나중에 시작한 재생이다(UE `GetCurrentActiveMontage`).
- `ReachTest`는 실제 판정과 같은 목표와 반경을 쓴다. 마지막 구간이면 `HasReachedDestination`, 아니면 `HasReachedCurrentTarget`의 값이다. UE는 진단용으로 따로 계산해서 도착 표지(`reachTestIncludes…`)를 무시한다. smart link가 스스로 도착을 판정하는 구간에서는 그 판정을 부르지 않고 거리만 보인다.
- `World` 모듈의 두 함수는 순수 가상이 아니다. 내비게이션을 흉내 내는 시험용 구현을 고치지 않아도 된다.
- 설정은 가상 함수가 없는 struct다. 그래서 `AiSenseTypeInfo::Of<Sense, Config>`가 `Config`의 `DescribeTo`를 부르는 함수를 만들어 둔다. 프로젝트의 감각도 자기 설정 struct에 `DescribeTo`를 두면 항목에 나온다.

## 15.3 AI 항목

대상이 없어도 돈다. 대상이 없거나 Pawn이 아니면 머리 위 표시만 그린다.

글(대상이 Pawn일 때, 위에서부터):

| 줄 | 나오는 때 |
|---|---|
| `Controller: 이름`, `Pawn: 이름` | 언제나. AI가 조종하지 않으면 `Controller: none` |
| `Movement mode: 모드, base: 바닥` | `Character`일 때. 바닥은 `Actor.Component`이고 없으면 `none` |
| `Navmesh: 이름, path following: 상태` | `AiController`일 때 |
| `Behavior: 상태, tree: 트리들` | brain이 있을 때. 트리는 behavior tree일 때만 |
| `Active task: task들` | behavior tree일 때 |
| `Ticking tasks: 수`와 task마다 한 줄 | tick하는 gameplay task가 있을 때 |
| `Gameplay tasks: 수`와 task마다 한 줄 | `GameplayTasksComponent`가 있을 때 |
| `Animation composition: 에셋, section: 이름, at: 초` | 메시가 컴포지션을 재생할 때 |

- 이동 상태는 `Moving (1..2/5)`처럼 지금 구간과 점의 수를 붙인다. 통로 없는 경로는 `(direct)`, 쓸 수 없는 경로는 `(invalid path)`다. smart link를 타는 중이면 뒤에 `(custom link)`를 붙인다. 이동 중이면 `dot`, `distance`, `height`가 뒤에 오고, 닿지 못한 값은 주황색이다.
- brain의 상태는 `Running`, `Paused`, `Inactive`다.
- 컴포지션을 아직 읽는 중이면 에셋 뒤에 `(loading)`만 쓴다. 멈춘 재생은 끝에 `(paused)`를 붙인다.
- gameplay task의 줄은 이름, `[instance]`, `상태:우선순위`, 주인, 필요한 자원이다. 상태는 활성이면 초록, 아니면 주황이다.

월드 표시:

- 대상의 머리 위(위치 + 충돌 원기둥의 반 높이)에 `Controller Pawn` 이름을 쓴다.
- `ai.debugger.draw_marks`(기본 켜짐)가 켜져 있으면 플레이어 자신의 Pawn과 대상을 뺀 모든 Pawn의 머리 위에 표시를 쓴다. AI가 조종하면 `AI`, 아니면 `Pawn`이다. AI에 brain이 없거나 brain이 돌지 않으면 빨강, 나머지는 초록이다.
- `ai.debugger.draw_paths`(기본 꺼짐)가 켜져 있으면 대상의 경로를 그린다. 통로의 다각형은 area 색으로 비치게 채우고(알파 90) 둘레에 같은 색의 선을 두르고, 경로 점은 상자, 점 사이는 선이다. 지난 곳은 회색(100), 앞은 밝은 회색(192)이다. 목표 Actor가 있으면 마지막 점에서 그 자리까지 흰 선을 긋는다. 모두 15cm 위에 그리고, 상자의 반 크기는 16cm다.

UE는 통로의 다각형을 `ai.debug.DrawPaths`와 관계없이 그린다. 여기는 경로와 같이 켜고 끈다. 통로만 남아 있으면 무엇을 끈 것인지 알기 어렵다.

## 15.4 BehaviorTree 항목

brain이 없으면 `Brain: none` 한 줄이다. 있으면 왼쪽 단의 첫 줄이 brain의 이름이고, 그 아래가 `BrainComponent::DescribeLogic`의 글이다. behavior tree가 아닌 brain도 같은 함수를 구현하면 나온다. 오른쪽 단(x 600)은 blackboard다.

- `BehaviorTreeComponent::DescribeLogic`은 쌓인 트리마다 `Behavior tree: 이름`을 쓰고, 뿌리에서 활성 노드까지 한 줄씩 쓴다. 줄은 `순번. 노드 이름 [설정 설명], 실행 값`이다(UE `GetRuntimeDescription`).
- 활성 decorator와 service를 그 뒤에 `* `로 표시해 쓴다. UE의 항목에는 없다. 남은 cooldown이나 시간 제한 같은 실행 값은 대부분 이 노드들에 있어서, 조상 노드만 쓰면 보이지 않는다.
- blackboard는 `BlackboardComponent::DebugInfoString(KeyWithValue)`의 줄이다. 첫 줄은 에셋의 이름이고, 그 아래 key는 흰색, 값은 노란색이다.
- `Shift+PageUp`, `Shift+PageDown`으로 blackboard를 다섯 줄씩 올리고 내린다. 첫 줄은 늘 남고, 마지막 key보다 더 내려가지 않는다. 대상이 바뀌면 처음으로 돌아간다. UE의 키는 `Shift++`, `Shift+-`인데, 숫자판의 `+`와 `-`는 항목의 줄을 옮기는 키라서 겹친다.

## 15.5 Perception 항목

perception component는 대상이 Pawn이면 `AiController`에 걸린 것, Pawn의 것, Controller의 것 순서로 찾는다. 대상이 Pawn이 아니면 그 Actor의 것이다(UE와 같다). 없으면 `Perception component: none` 한 줄이다.

- 아는 대상마다 만료되지 않은 자극을 그린다. 자극의 자리(30cm 위)에 반지름 30cm의 점을 두고 `감각: 세기 age: 초`를 붙인다. 받은 자리에서 자극까지 감각의 색으로, 아는 Actor에서 자극까지 검은색으로 선을 긋는다.
- 그 뒤 감각 설정마다 `DescribeTo`를 부른다. 기본은 `이름: color`이고 `color`가 감각의 색이다.
- sight는 알아채는 거리(초록)와 놓치는 거리(분홍)를 글과 원기둥으로 보인다. 시야각은 꼭짓점에서 앞, 왼쪽, 오른쪽으로 뻗는 선 셋이고, 가까운 쪽을 자르는 거리가 있으면 그 거리의 두 선으로 잇는다.
- hearing은 듣는 거리를 글과 노란 원기둥으로 보인다.

## 15.6 PerceptionSystem 항목

`N Listeners`를 쓰고, 만들어진 감각마다 `DescribeTo`를 부른다. sight는 대상의 수와 질의의 수(범위 안, 범위 밖)를 쓴다. UE의 `Pending`은 비동기 trace의 대기 수인데 우리 sight는 그 자리에서 trace하므로 없다.

## 15.7 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID118 | 판단의 설명은 `BrainComponent`의 가상 함수다 | StateTree처럼 `Ai` 밖의 brain도 항목을 새로 만들지 않고 나온다. `Gameplay`는 디버거에 기댈 수 없으므로 글(`String`)만 붙인다 |
| AID119 | 감각 설정의 설명은 `AiSenseTypeInfo`가 형식으로 고른다 | 설정은 리플렉션 struct라 가상 함수를 둘 수 없다. 형식과 설정의 짝은 이미 그 표가 안다 |
| AID120 | 활성 decorator와 service도 보인다 | 실행 값이 그 노드들에 있다(15.4절) |
| AID121 | 도착 판정의 값은 실제 판정과 같은 식으로 낸다 | 진단이 판정과 다르면 "왜 도착하지 않나"를 볼 수 없다 |

## 15.8 UE와 다른 점

1. blackboard를 올리고 내리는 키가 다르다(15.4절).
2. 머리 위의 표시가 그림이 아니라 글자다. AI가 조종하지 않는 Pawn은 `Pawn`으로 가른다.
3. 통로의 다각형을 경로와 같이 켜고 끈다(15.3절).
4. 활성 decorator와 service가 나온다(AID120).
5. 이동의 `dot`, `distance`, `height`가 실제 판정의 값이다(AID121).
6. 서버와 클라이언트의 이동 모드를 따로 쓰는 줄은 GD7이 정한다.
7. 재생 중인 컴포지션은 에셋의 id로 나온다. 쿠킹한 에셋에는 이름이 없다.

## 15.9 시험

- `ReachTest`: 이동 중이 아니면 비었음, 중간 구간과 마지막 구간의 값, 값마다 실제 판정과 같은 결론.
- `PolyOutline`: 바닥 다각형의 점과 색, off-mesh 연결의 두 끝, 무효 ref, 범위 밖 agent.
- `AgentNameFor`: 이름 있는 agent와 없는 agent.
- behavior tree의 설명: 뿌리에서 활성 task까지의 차례, 하위 트리, 활성 decorator의 실행 값, 돌지 않는 트리.
- AI 항목: AI가 없는 Pawn, 멈춘 AI, 이동 중인 AI, gameplay task, 머리 위 표시의 색과 빼는 Pawn, CVar 둘.
- BehaviorTree 항목: blackboard의 단과 색, 올리고 내리기의 양 끝, 대상이 바뀌면 처음으로, brain이 없는 대상.
- Perception 항목: component를 찾는 순서, 자극의 점과 선, 만료된 자극은 빠짐, sight와 hearing의 도형, 설명을 따로 두지 않은 설정.
- PerceptionSystem 항목: listener의 수, 감각의 줄.
- 모듈을 적재하면 항목 넷이 목록에 있고, 내리면 없다.
