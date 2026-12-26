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
- `ReachTest`는 실제 판정과 같은 목표와 반경을 쓴다. 마지막 구간이면 `HasReachedDestination`, 아니면 `HasReachedCurrentTarget`의 값이다. UE는 진단용으로 따로 계산해서 도착 표지(`reachTestIncludes…`)를 무시한다. smart link가 스스로 도착을 판정하는 구간에서는 그 판정을 부르지 않고 거리만 보인다. 가운데 구간에서도 목적지의 허용 반경 안에 들어오면 이동이 끝나는데, 그 판정의 값은 따로 보이지 않는다. 마지막 구간에서는 `dot`이 판정에 들지 않는다.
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

- 표시보다 글을 먼저 넣는다. 글자의 수에는 상한(4096)이 있어서, Pawn이 아주 많으면 표시의 뒤가 빠진다.
- 이동 상태는 `Moving (1..2/5)`처럼 지금 구간과 점의 수를 붙인다. 통로 없는 경로는 `(direct)`, 쓸 수 없는 경로는 `(invalid path)`다. smart link를 타는 중이면 뒤에 `(custom link)`를 붙인다. 이동 중이면 `dot`, `distance`, `height`가 뒤에 온다. 거리와 높이가 도착으로 볼 만큼 가깝지 않으면 주황색이다. `dot`은 음수일 때(구간의 끝을 지나쳤을 때) 주황색이다.
- brain의 상태는 `Running`, `Paused`, `Inactive`다.
- 컴포지션을 아직 읽는 중이면 에셋 뒤에 `(loading)`만 쓴다. 멈춘 재생은 끝에 `(paused)`를 붙인다.
- gameplay task의 줄은 이름, `[instance]`, `상태:우선순위`, 주인, 필요한 자원이다. 상태는 활성이면 초록, 아니면 주황이다.

월드 표시:

- 대상의 머리 위(위치 + 충돌 원기둥의 반 높이)에 `Controller Pawn` 이름을 쓴다.
- `ai.debugger.draw_marks`(기본 켜짐)가 켜져 있으면 플레이어 자신의 Pawn과 대상을 뺀 모든 Pawn의 머리 위에 표시를 쓴다. AI가 조종하면 `AI`, 아니면 `Pawn`이다. AI에 brain이 없거나 brain이 돌지 않으면 빨강, 나머지는 초록이다.
- `ai.debugger.draw_paths`(기본 꺼짐)가 켜져 있으면 대상의 경로를 그린다. 통로의 다각형은 area 색으로 비치게 채우고(알파 90) 둘레에 같은 색의 선을 두르고, 경로 점은 상자, 점 사이는 선이다. 지난 곳은 회색(100), 앞은 밝은 회색(192)이다. 목표 Actor가 있으면 마지막 점에서 그 자리까지 흰 선을 긋는다. 모두 15cm 위에 그리고, 상자의 반 크기는 16cm다.

UE는 통로의 다각형을 `ai.debug.DrawPaths`와 관계없이 그린다. 여기는 경로와 같이 켜고 끈다. 통로만 남아 있으면 무엇을 끈 것인지 알기 어렵다.

## 15.4 BehaviorTree 항목

brain은 대상을 조종하는 `AiController`의 것이고, 없으면 대상 Actor에 붙은 것이다(StateTree로 도는 문처럼 Controller가 없는 Actor — [게임플레이 디버거](../GameplayDebugger/04-SystemCategories.ko.md) 4.2절). 둘 다 없으면 `Brain: none` 한 줄이다. 있으면 왼쪽 단의 첫 줄이 brain의 이름이고, 그 아래가 `BrainComponent::DescribeLogic`의 글이다. behavior tree가 아닌 brain도 같은 함수를 구현하면 나온다. 오른쪽 단(x 600)은 blackboard다.

- `BehaviorTreeComponent::DescribeLogic`은 쌓인 트리마다 `Behavior tree: 이름`을 쓰고, 뿌리에서 활성 노드까지 한 줄씩 쓴다. 줄은 `순번. 노드 이름 [설정 설명], 실행 값`이다(UE `GetRuntimeDescription`).
- 활성 decorator와 service를 그 뒤에 `* `로 표시해 쓴다. UE의 항목에는 없다. 남은 cooldown이나 시간 제한 같은 실행 값은 대부분 이 노드들에 있어서, 조상 노드만 쓰면 보이지 않는다.
- blackboard는 `BlackboardComponent::DebugInfoString(KeyWithValue)`의 줄이다. 첫 줄은 에셋의 이름이고, 그 아래 key는 흰색, 값은 노란색이다.
- `Shift+PageUp`, `Shift+PageDown`으로 blackboard를 다섯 줄씩 올리고 내린다. 첫 줄은 늘 남고, 마지막 key보다 더 내려가지 않는다. 대상이 바뀌면 처음으로 돌아간다. UE의 키는 `Shift++`, `Shift+-`인데, 숫자판의 `+`와 `-`는 항목의 줄을 옮기는 키라서 겹친다.

## 15.5 Perception 항목

perception component는 대상이 Pawn이면 `AiController`에 걸린 것, Pawn의 것, Controller의 것 순서로 찾는다. 대상이 Pawn이 아니면 그 Actor의 것이다. UE는 AIController가 있는데 거기에 걸린 것이 없으면 Controller에 붙은 component를 찾지 않는다. 여기는 찾는다. 없으면 `Perception component: none` 한 줄이다.

- 아는 대상마다 만료되지 않은 자극을 그린다. 자극의 자리(30cm 위)에 반지름 30cm의 점을 두고 `감각: 세기 age: 초`를 붙인다. 받은 자리에서 자극까지 감각의 색으로, 아는 Actor에서 자극까지 검은색으로 선을 긋는다.
- 그 뒤 감각 설정마다 `DescribeTo`를 부른다. 기본은 `이름: color`이고 `color`가 감각의 색이다.
- sight는 알아채는 거리(초록)와 놓치는 거리(분홍)를 글과 원기둥으로 보인다. 시야각은 꼭짓점에서 앞, 왼쪽, 오른쪽으로 뻗는 선 셋이고, 가까운 쪽을 자르는 거리가 있으면 그 거리의 두 선으로 잇는다.
- hearing은 듣는 거리를 글과 노란 원기둥으로 보인다.

## 15.6 PerceptionSystem 항목

`N Listeners`를 쓰고, 만들어진 감각마다 `DescribeTo`를 부른다. sight는 대상의 수와 질의의 수(범위 안, 범위 밖)를 쓴다. UE의 `Pending`은 비동기 trace의 대기 수인데 우리 sight는 그 자리에서 trace하므로 없다.

## 15.7 EQS 항목

대상과, 대상이 Pawn이면 그 Controller가 주인인 질의의 마지막 결과를 보인다. 질의는 끝나면 사라지므로 `EnvQueryManager`가 결과를 따로 남긴다.

### 15.7.1 질의의 기록

`EnvQueryRecord`(`Ai/Eqs/EnvQueryRecord.h`)는 끝난 질의 하나의 사본이다. 만든 뒤에는 바뀌지 않는다.

| 값 | 내용 |
|---|---|
| `query`, `owner`, `queryId`, `mode` | 질의의 template, 주인, 번호, 고르는 방식 |
| `time` | 끝난 World 시각(초) |
| `option` | 마지막으로 돈 option. 앞의 option들은 유효한 item을 내지 못했다 |
| `items` | 그 option의 모든 item. 고른 하나, 나머지 유효한 item, 걸러진 item의 차례다. 유효한 것끼리는 점수 큰 것부터다 |
| `validCount`, `singleResult` | 유효한 item의 수, 하나를 고르는 질의인지 |
| `rawData`, `values`, `scores` | item의 값, item마다 시험마다의 값과 점수 |

- 걸러진 item은 어느 시험에서 떨어졌는지와 그때의 값을 가진다. UE는 떨어진 item의 값으로 늘 −1을 보인다. 값을 알아야 문턱을 고칠 수 있으므로 여기는 시험이 낸 값을 남긴다.
- 사본은 item을 버리기 직전에 만든다. 하나를 고를 때(`PickSingleItem`), 모두 돌려줄 때 버린 item을 빼기 전, 유효한 item이 없어 비우기 전이다. 시간이 모자라 마지막 거름이 하나를 고르지 못하고 끝난 질의는 끝난 그대로 남긴다.
- 마지막 거름에서 고른 item은 그 시험의 값과 점수가 0이다. 통과했는지만 보고 멈추기 때문이다. 시험이 item을 값 없이 통과시켰으면 값은 `SKIP`이다. 아직 보지 않은 item도 유효한 쪽에 남는다. 모두 UE와 같다.
- 시간 제한 안에서 끝난 질의와 `RunInstantQuery`를 남긴다. 중단된 질의, 주인이 사라진 질의, 저장에 실패한 질의는 남기지 않는다.
- 같은 주인과 같은 질의의 기록은 새것으로 바꾼다. 질의는 에셋으로 가른다. template을 다시 만들어도 같은 질의다. 에셋 없이 만든 질의는 template으로 가른다. UE는 이름으로 가려서, 이름이 같은 다른 에셋의 기록이 서로를 지운다.
- 주인이 사라진 기록은 다음 기록이 들어온 뒤의 Tick에 버린다.
- 기록의 수는 CVar `ai.eqs.recorded_queries`(기본 1024)로 정한다. 넘으면 오래된 것부터 버린다. 0이면 기록하지 않고, 있던 기록도 다음 Tick에 버린다. 디버그 그리기가 빠지는 빌드에서는 기본이 0이다.
- 기록하지 않는 질의에는 비용이 없다. 기록할 메모리를 얻지 못하면 Warning을 한 번 남기고 그 질의만 기록하지 않는다. 질의의 결과는 그대로다.
- `ClearTemplateCache`가 기록도 비운다. 기록이 template을 쥐기 때문이다. 기록이 남아 있는 동안에는 그 질의의 노드도 남는다.

`EnvQueryManager::RecordsOf(owner, out)`이 그 주인의 기록을 새것부터 붙인다.

### 15.7.2 시험의 설명

`EnvQueryRuntimeTest`에 가상 함수 둘을 둔다. 문맥(`EnvQueryDescribeContext`)은 World와 에셋의 이름 풀이다.

| 함수 | 하는 일 | 기본 | UE |
|---|---|---|---|
| `DescribeTo(context, out)` | 제목 한 줄 | 노드 이름 | `GetDescriptionTitle` |
| `DescribeDetailsTo(context, out)` | 거르기와 점수의 조건 한 줄 | `AppendRules` | `GetDescriptionDetails` |

`AppendRules(context, condition, out)`은 `at least 100.00, prefer greater [x1.00]` 같은 글을 붙인다. 참거짓 시험은 `condition`을 써서 `require not hit, don't score`처럼 쓴다. 참거짓 시험이 `Constant`가 아닌 식으로 점수를 주면 점수가 높은 쪽을 쓴다(`prefer not hit [x1.00]`). provider에 묶인 값은 숫자 대신 매개변수 이름이나 provider의 형식 이름으로 나온다.

| 시험 | 제목 | 세부의 앞 |
|---|---|---|
| Distance | `노드: to Querier`. 방식이 있으면 노드 뒤에 `2D`, `Z`, `absolute Z` | — |
| Dot | `노드: [Querier rotation] and [Querier to Item]` | 절댓값이면 `absolute` |
| Trace | `노드: from Querier on Visibility` | `sphere (radius 10.00)`, `complex` |
| Overlap | `노드: box (half extent 10.00 10.00 10.00) on WorldStatic` | `blocking only`, `complex` |
| Volume | `노드: 문맥이나 클래스` | `complex shape`이나 `bounds only` |
| Project | 노드 이름 | `navmesh`나 채널 |
| Pathfinding | `노드: PathLength from Querier`. batch면 끝에 `[batch]` | `discard unreachable`이나 `score unreachable as 0` |

### 15.7.3 화면

글(위에서부터):

1. `Queries: 수, press [NumpadMultiply] to cycle`. 하나뿐이면 키를 쓰지 않는다. 가장 최근의 다섯까지 보인다. 보고 있는 질의가 다섯 밖으로 밀리면 다섯 번째 자리에 남는다. 기록하지 않으면 `Queries are not recorded: ai.eqs.recorded_queries is 0`만 쓴다.
2. 질의마다 `[번호] 이름`. 고른 것이 초록이고 나머지는 회색이다. 이름 차례로 놓는다.
3. `Finished: 시각 (수 s ago), picks 방식`
4. `Options: [이름] [이름]`. 쓴 option이 초록이다.
5. 보고 있는 item. 유효하면 `Selected item: 번호`, 걸러졌으면 `Selected item 번호 (설명) failed test 번호: 제목 (세부)`와 `Value: 값`이다.
6. `Details: on, press [NumpadDivide] to toggle`과 item의 표

표는 유효한 item 열 개까지다. 첫 줄은 유효한 item의 수와 열의 이름이다. 열은 item의 설명(40 byte까지), 점수, 시험마다의 점수와 값이다. 점수는 시험 점수의 합이고(결과를 정규화하기 전), 아래의 막대는 보이는 줄 가운데 가장 높은 것을 가득 채운다. 점수는 초록, 값은 밝은 회색이고, 점수가 0에 가까우면 둘 다 어둡다. 시험을 건너뛴 값은 `SKIP`이다. 보이는 item의 점수가 모두 0인 시험은 열을 두지 않고, 표 아래에 남은 시험의 제목과 세부를 쓴다. 보고 있는 item이 열 번째보다 뒤면 마지막 줄에 그 item을 넣고, 그 줄의 바탕은 노랗다.

월드 표시:

- item마다 반지름 30cm의 점을 두고 흰 글자를 붙인다. 점은 꽉 찬 정이십면체다. 하나를 고른 질의면 고른 것이 밝은 초록에 `Winner 점수`, 나머지가 어두운 초록에 점수다. 아니면 점수에 따라 빨강에서 초록이다. 모두 양수면 0이 빨강이다. 시험이 없는 질의는 하늘색이다. 걸러진 item은 파랑이고 `노드 이름(시험 번호)`을 붙인다.
- 보고 있는 item에는 그 점을 덮는 빨간 점(33cm)과 위로 벌어진 원뿔을 더한다. 보고 있는 item은 시점의 앞쪽에서 방향이 시선에 가장 가까운 것이다.
- 2048개까지만 그린다. 넘으면 `Drawing 2048 of 수 items`를 쓴다.
- 자리가 없는 item(위치 형식이 아니거나 Actor가 사라짐)은 그리지 않는다.

질의를 고르는 키를 누르면 다음 질의로 넘어간다. 고른 질의는 번호가 아니라 주인과 에셋으로 기억한다. 새 결과가 와도 고른 질의가 바뀌지 않는다. 목록이 비었을 때 누른 키는 버린다. 그 질의의 기록이 없어지면 가장 최근의 것으로 돌아간다.

## 15.8 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| AID118 | 판단의 설명은 `BrainComponent`의 가상 함수다 | StateTree처럼 `Ai` 밖의 brain도 항목을 새로 만들지 않고 나온다. `Gameplay`는 디버거에 기댈 수 없으므로 글(`String`)만 붙인다 |
| AID119 | 감각 설정의 설명은 `AiSenseTypeInfo`가 형식으로 고른다 | 설정은 리플렉션 struct라 가상 함수를 둘 수 없다. 형식과 설정의 짝은 이미 그 표가 안다 |
| AID120 | 활성 decorator와 service도 보인다 | 실행 값이 그 노드들에 있다(15.4절) |
| AID121 | 도착 판정의 값은 실제 판정과 같은 식으로 낸다 | 진단이 판정과 다르면 "왜 도착하지 않나"를 볼 수 없다 |
| AID122 | 질의의 기록은 결과와 따로인 사본이고 수에 상한이 있다 | UE는 질의 객체 자체를 주인마다 쥐고, 사라진 주인의 것만 버린다. 살아 있는 AI가 많으면 상한 없이 는다. 결과를 받는 쪽이 item을 고쳐도 기록이 바뀌지 않는다 |
| AID123 | 기록은 디버거를 켜기 전에도 남긴다 | 한 번만 도는 질의는 디버거를 켠 뒤에는 볼 수 없다. 개발 빌드의 기본값이고 CVar로 끈다 |
| AID124 | 시험의 설명은 실행 시험이 낸다 | 쿠킹한 게임에는 에셋 노드가 없고 template만 남는다 |

## 15.9 UE와 다른 점

1. blackboard를 올리고 내리는 키가 다르다(15.4절).
2. 머리 위의 표시가 그림이 아니라 글자다. AI가 조종하지 않는 Pawn은 `Pawn`으로 가른다.
3. 통로의 다각형을 경로와 같이 켜고 끈다(15.3절).
4. 활성 decorator와 service가 나온다(AID120).
5. 이동의 `dot`, `distance`, `height`가 실제 판정의 값이다(AID121).
6. 서버와 클라이언트의 이동 모드를 따로 쓰는 줄은 GD7이 정한다.
7. 재생 중인 컴포지션은 에셋의 id로 나온다. 쿠킹한 에셋에는 이름이 없다.
8. EQS 항목은 2초마다가 아니라 매 프레임 새 기록을 본다. UE의 간격은 서버에서 보내는 비용 때문이다.
9. EQS 질의의 목록은 시각이 아니라 이름 차례다. 질의 둘이 번갈아 끝나면 줄이 계속 뒤바뀐다.
10. AI 항목의 줄은 해당하는 것이 있을 때만 나온다. navmesh와 경로의 줄은 Character가 아닌 Pawn에도 나온다. UE는 Character에만 쓰고, Character면 재생 중인 것이 없어도 montage의 줄을 쓴다.
11. 대상의 머리 위에는 이름만 뜬다. UE는 더 큰 아이콘도 그린다. 이름은 한 가지 색이다.
12. blackboard는 brain이 아니라 `AiController`에서 얻는다.
13. 걸러진 item의 값이 −1이 아니라 시험이 낸 값이다(15.7.1절).
14. 참거짓 시험의 `prefer`가 바라는 값도 본다. UE는 점수 계수의 부호만 봐서 `hit`이 아니기를 바라는 시험도 `prefer hit`으로 쓴다.
15. 기준값이 있는 시험은 `prefer near 300.00`이나 `far from`으로 쓴다. UE는 `greater`나 `lesser`다.
16. 질의의 기록을 이름이 아니라 에셋으로 가른다(15.7.1절).
17. 보고 있는 item의 표시가 선이 아니라 꽉 찬 구다.

## 15.10 시험

- `ReachTest`: 이동 중이 아니면 비었음, 중간 구간과 마지막 구간의 값, 값마다 실제 판정과 같은 결론.
- `PolyOutline`: 바닥 다각형의 점과 색, off-mesh 연결의 두 끝, 무효 ref, 범위 밖 agent.
- `AgentNameFor`: 이름 있는 agent와 없는 agent.
- behavior tree의 설명: 뿌리에서 활성 task까지의 차례, 하위 트리, 활성 decorator의 실행 값, 돌지 않는 트리.
- AI 항목: AI가 없는 Pawn, 멈춘 AI, 이동 중인 AI, gameplay task, 머리 위 표시의 색과 빼는 Pawn, CVar 둘.
- BehaviorTree 항목: blackboard의 단과 색, 올리고 내리기의 양 끝, 대상이 바뀌면 처음으로, brain이 없는 대상.
- Perception 항목: component를 찾는 순서, 자극의 점과 선, 만료된 자극은 빠짐, sight와 hearing의 도형, 설명을 따로 두지 않은 설정.
- PerceptionSystem 항목: listener의 수, 감각의 줄.
- 질의의 기록: 고르는 방식마다의 차례와 유효 수, 걸러진 item의 시험과 값, 정렬 뒤에도 값과 점수가 item과 맞음, 마지막 option, item이 없는 질의, 바꾸기와 상한, 0, 중단된 질의, 메모리 부족, 캐시 비우기.
- 시험의 설명: 시험마다 제목과 세부, provider에 묶인 값, 거르기와 점수의 조합.
- EQS 항목: 질의가 없음, 목록과 고르기, 새 결과가 와도 그대로인 고르기, 보고 있는 item, 표의 열과 줄, 월드 표시의 색과 글, 그리는 수의 상한.
- 모듈을 적재하면 항목 다섯이 목록에 있고, 내리면 없다.
