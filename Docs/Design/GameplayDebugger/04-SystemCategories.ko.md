# 게임플레이 디버거 — 4. 다른 시스템의 항목(GD5)

[목차](README.ko.md)

## 4.1 범위

AI 모듈 밖의 시스템 넷이다. 항목은 그 시스템의 모듈이 가진다.

| 단계 | 항목 | 모듈 | 자리 | 처음 상태 | 대상 | UE |
|---|---|---|---|---|---|---|
| GD5a | `BehaviorTree`에 StateTree를 더한다 | `StateTree`, `GameplayStateTree`, `Ai` | 2(그대로) | 그대로 | 필요 | `UStateTreeComponent::GetDebugInfoString` |
| GD5b | `Abilities` | `Abilities` | 빈 자리 | 꺼짐 | 필요 | `FGameplayDebuggerCategory_Abilities` |
| GD5c | `SmartObject` | `SmartObjects` | 빈 자리 | 꺼짐 | 없어도 된다 | `FGameplayDebuggerCategory_SmartObject` |
| GD5d | `Navmesh` | `Navigation` | 0 | 꺼짐 | 없어도 된다 | `FGameplayDebuggerCategory_Navmesh` |

`Abilities`, `SmartObjects`, `Navigation`은 `GameplayDebugger`에 비공개로 기댄다. 공개 헤더에는 디버거가 나오지 않는다. 애니메이션의 항목 `Animation`은 모듈 `AnimationDebug`가 올린다([애니메이션 그래프 20.5절](../AnimationGraph/20-ScriptDebugDetail.ko.md)). `WorldIntegration`이 `Gameplay`에 기대지 않게 하려고 모듈을 나눴다.

## 4.2 StateTree(GD5a)

StateTree는 항목을 따로 만들지 않는다. `StateTreeComponent`가 `BrainComponent`이므로 `BehaviorTree` 항목이 `DescribeLogic`으로 보인다. UE도 같다.

`StateTree/Execution/DescribeStateTree.h`의 `DescribeStateTree(data, out)`이 실행 하나를 여러 줄의 글로 `StringBuilderBase`에 붙인다. 고치지 않고 읽기만 한다.

```text
Status: Running
State tree: ST_Guard
  evaluator: Sense Enemies
  global task: Watch Health
[Combat]
  task: Pick Target
  [Attack]
    task: Play Swing
```

- 부른 에셋(`LinkedAsset`)의 tree가 시작하는 자리마다 `State tree: 이름`과 그 tree의 전역 노드를 다시 쓴다.
- 상태는 활성 경로의 차례이고 한 단계마다 두 칸 들여 쓴다. 꺼진 task는 쓰지 않는다.
- 노드가 나란히 돌리는 다른 tree(`Run Parallel State Tree`)의 안은 쓰지 않는다. 그 task의 이름만 나온다. UE도 같다.
- 돌고 있지 않으면 `Status`에 마지막 결과(없으면 `Not running`)를 쓰고 tree의 이름에서 끝낸다. template이 없으면 `State tree: none`이다.

`StateTreeComponent::DescribeLogic`은 이것을 부르고, 멈췄으면 앞에 `Paused`를, 에셋을 기다리면 `Loading`을 쓴다.

`BehaviorTree` 항목은 대상을 조종하는 `AiController`의 brain을 먼저 보고, 없으면 대상 Actor에 붙은 `BrainComponent`를 본다. 문이나 상자처럼 Pawn이 아닌 Actor가 StateTree로 도는 것을 볼 때 쓴다. UE의 항목은 AIController의 것만 본다.

## 4.3 Abilities(GD5b)

`FindAbilitySystem(world, target)`의 컴포넌트를 본다. 없으면 `Ability system: none` 한 줄이다. 첫 줄은 부분 넷의 켜짐과 키다. 켠 것은 초록, 끈 것은 회색이다. 키는 UE와 같고, 처음에는 모두 켜져 있다.

| 키 | 부분 | 줄 |
|---|---|---|
| `Shift+1` | 태그 | `Owned tags: 수`, 그 아래 태그들. 둘 이상이면 `(x수)`를 붙인다. 한 줄은 100글자를 넘지 않는다 |
| `Shift+2` | 능력 | `Abilities: 수  active: 수`, 능력마다 이름, `source`, `level`, cooldown |
| `Shift+3` | 효과 | `Effects: 수`, 효과마다 이름, `source`, `duration`, `period`, `stacks`, `level` |
| `Shift+4` | 수치 | `Attributes: 수`, 수치마다 `이름: 지금 값 [바탕 값]` |

- 능력은 이름 순서다. 도는 능력은 하늘색, 나머지는 노란색이다. 에셋을 기다리면 `loading`을 붙인다. UE의 항목에는 cooldown이 없다. 누른 능력이 왜 나가지 않는지 볼 때 가장 먼저 찾는 값이라 더한다.
- 억제된 효과는 이름 앞에 붉은 `!!`를 붙인다. 기간은 `남은 시간 / 전체`이고 끝이 없으면 `INF`다. UE는 전체만 보인다. `stacks`는 둘 이상일 때만 쓴다.
- `source`는 다른 쪽이 주었을 때만 쓴다. 능력은 준 물건(`sourceObject`), 효과는 건 Actor(`instigator`)다. `level`은 1이 아닐 때만 쓴다.
- 수치는 필드 이름의 순서로 세 열이고 `묶음.필드`로 쓴다. 바뀐 수치는 이름 앞에 `*`를 붙이고 바탕 값을 함께 쓴다.
- 서버와 클라이언트의 값을 견주는 색은 GD7에서 더한다.

값을 바꾼 쪽까지 보려면 콘솔 명령 `game.abilities.dump`를 쓴다. 디버거는 한 화면에 들어갈 것만 보인다.

## 4.4 SmartObject(GD5c)

대상이 없어도 된다. World의 모든 객체를 본다. `SmartObjectSubsystem`이 없으면 붉은 글 한 줄이다.

글은 모음의 항목 수, 객체 수(켜짐 / 꺼짐), 등록된 컴포넌트 수, 키 셋의 상태다.

| 키 | 보이는 것 | 처음 |
|---|---|---|
| `Shift+I` | 객체와 자리의 실행 태그 | 꺼짐 |
| `Shift+O` | 자리의 상세. 끄면 객체마다 상자 하나다 | 꺼짐 |
| `Shift+P` | 자리의 입구. 켜면 자리의 상세도 켜진다. 자리의 상세를 끄면 같이 꺼진다 | 꺼짐 |

- UE의 키는 숫자판의 `+`, `*`, `-`인데 우리는 그 키로 항목의 줄을 옮긴다(3장). 그래서 글자 키를 쓴다.
- 시점의 앞에 있고 `smart_object.debugger_distance`(기본 5,000cm) 안인 것만 그린다. UE는 시야 원뿔 안이면 거리와 관계없이 그린다. 객체가 많은 맵에서 도형의 상한이 먼 것으로 차지 않게 한다.
- 객체의 상자는 반 크기 50cm의 노란 상자다. 자리는 바닥에서 2cm 위에 반지름 40cm의 노란 원, 그 안에 반지름 30cm의 상태 원, 앞을 가리키는 80cm 화살표다.
- 상태의 색: 빈 자리는 초록, 예약은 금색, 점유는 붉은색, 꺼진 자리는 밝은 회색, 꺼진 객체의 자리는 검은색이다. 꺼진 객체는 객체의 자리에 끈 까닭의 태그를 흰 글자로 쓴다(`Disabled: 까닭, 까닭`). 자리의 상세를 끈 동안에도 보인다. UE는 자리마다 같은 글을 겹쳐 쓴다.
- 객체의 태그는 까닭과 한 줄에, 자리의 태그는 자리 바로 아래에 쓴다. 객체와 첫 자리는 흔히 같은 곳이라 글자가 겹치지 않게 한다.
- 자리를 쓰는 Actor가 있으면 자리에서 그 Actor까지 선을 긋고 이름을 쓴다.
- 입구는 정의에 놓인 곳에 40cm 화살표로 그린다. 들어가는 입구는 안쪽, 나오는 입구는 바깥쪽이고, 둘 다면 화살표도 둘이다. `UpdateEntrance`로 확인해 쓸 수 있으면 초록, 아니면 붉은색이다. 확인한 위치(navmesh와 바닥에 맞춘 곳)가 2cm보다 멀면 선으로 잇는다.
- 대상이 있으면 그 Actor를 사용자로 본다. navmesh가 없으면 navmesh로 옮기는 확인을 빼고 그렇다고 한 줄 쓴다. 사용자의 크기를 모르면 기본 캡슐(반지름 35, 높이 180)로 본다. 그대로 물으면 입구마다 오류 로그가 나기 때문이다.
- 확인마다 trace가 돈다. 그래서 켰을 때만, 거리 안의 자리만 한다.
- 대상의 filter나 trace 설정을 쓸 수 없으면 붉은 글 한 줄을 쓰고 입구를 그리지 않는다. 까닭은 로그에 한 번 남는다. 대상이 바뀌거나, navmesh가 생기거나, `Shift+P`를 다시 누를 때만 다시 확인한다. 입구마다 묻고 실패하면 로그가 넘친다.
- 200ms마다 다시 모은다. World의 모든 객체를 보기 때문이다. 키를 누르거나 대상이 바뀌면 바로 모은다.
- UE가 그리는 확인용 충돌 형상과 자리의 사용자 충돌은 그리지 않는다. Strata의 정의 에디터가 그릴 몫이다.

`SmartObjectSubsystem`에 진단용 공개 함수를 더한다. 편집기와 콘솔 명령도 쓴다.

| 함수 | 하는 일 | UE |
|---|---|---|
| `AppendObjects(out)` | 살아 있는 객체의 handle을 등록 순서로 붙인다 | `DebugGetRuntimeObjects` |
| `ReadTags(object, fn)` | 객체의 실행 태그로 `fn`을 부른다. `ReadSlotTags`의 짝이다 | `GetTags` |
| `AppendDisabledReasons(object, out)` | 객체를 끈 까닭의 태그를 붙인다. 게임 규칙의 까닭도 든다 | `DebugGetDisableFlagsString` |
| `CollectionEntryCount()`, `RegisteredComponentCount()` | 모음의 객체 수, 묶인 컴포넌트 수. 없애는 중인 객체는 `AppendObjects`처럼 세지 않는다 | `DebugGetNum…` |

## 4.5 Navmesh(GD5d)

대상 Pawn의 둘레에 있는 navmesh를 그린다. 콘솔 변수 `navigation.draw`는 시점의 둘레를 모두 그리는데, 이 항목은 한 agent의 tile 몇 개만 보인다. AI가 왜 그쪽으로 가지 못하는지 볼 때 쓴다.

글:

| 줄 | 내용 |
|---|---|
| `Pending tiles: 수, running jobs: 수` | 다시 지을 tile과 짓고 있는 job. 0이면 초록, 아니면 붉은색 |
| `Agents: 이름 \| 이름` | 설정한 agent |
| `Navmesh: [번호/수] 이름` | 보고 있는 agent. 짓지 않았으면 `(not built)`, 둘레에 tile이 없으면 `(too far from navmesh)`를 붉게 붙인다. agent가 하나면 번호를 쓰지 않고, 이름이 없는 agent는 `(unnamed)`다 |
| 키 셋 | `Shift+N` 다음 agent, `Shift+M` 대상과 플레이어 사이 바꾸기, `Shift+L` 지금 자리에 고정. 다음 agent는 agent가 둘 이상일 때, 대상과 플레이어 사이 바꾸기는 대상이 있을 때만 쓴다 |

- 대상이 바뀌면 그 Pawn이 쓰는 agent를 고른다(`FindAgent`). World에 한 번뿐인 Warning(모르는 agent 이름과 크기)을 디버거가 먼저 쓰지 않는다. 대상이 없으면 플레이어의 Pawn, 그것도 없으면 시점의 둘레다. 이동 컴포넌트가 없는 대상은 보던 agent를 바꾸지 않는다.
- 대상을 놓으면 플레이어의 둘레를 보던 것도 풀린다. 다음 대상은 다시 그 둘레를 본다.
- 자리가 든 tile을 가운데 두고 `navigation.debugger_tiles`(기본 3) × 같은 수의 tile을 그린다. 짝수면 하나 올린다. 최대는 9다.
- 그리는 것은 면(area 색), 다각형 변, 경계 변, 두 끝이 붙은 링크다. `navigation.debugger_forbidden`(기본 꺼짐)을 켜면 기본 filter가 지나지 못하는 면을 검게 칠한다. 색과 높이는 9장([내비게이션](../Navigation/09-DebugDrawing.ko.md))과 같다. 링크는 네 마디 호이고 갈 수 있는 끝에 화살촉이 있다.
- 1초마다 다시 모은다. UE는 5초다. 값은 `navigation.draw`와 같은 길(`AppendDebugGeometry`)로 꺼내므로 싸다. 키를 누르거나 대상이 바뀌면 바로 모은다.
- UE의 octree 잠금, 짓기 잠금, 짓기 멈춤의 줄은 없다. 우리에게 그 상태가 없다.

메모리가 모자라 tile이나 모양을 꺼내지 못하면 `(incomplete)`다. `(too far from navmesh)`라고 하지 않는다.

면과 변이 많아서 보고서의 도형 상한에 닿을 수 있다. 그래서 상한을 4,096에서 16,384로 올린다(GDD7). 가운데 tile부터 넣으므로 넘으면 바깥 tile이 빠진다.

## 4.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| GDD6 | StateTree 항목을 따로 두지 않는다 | 한 Actor의 판단은 brain 하나가 한다. 항목이 둘이면 어느 쪽을 켜야 하는지 먼저 알아야 한다 |
| GDD7 | navmesh도 보고서의 도형으로 낸다. `LineBatcher`에 바로 그리지 않는다 | 보고서만 보내면 서버의 navmesh를 볼 수 있다(GD7). UE도 형상을 묶어 보낸다 |
| GDD8 | Smart Object의 확인은 공개 함수로만 한다 | 확인하는 함수는 filter와 trace를 부른다. 안의 표를 순회하면서 부르면 고치기 금지 구간에 걸린다. handle을 먼저 모으고 하나씩 묻는다 |

## 4.7 시험

- `DescribeStateTree`: 활성 경로의 들여쓰기, 부른 에셋의 머리 줄, 꺼진 노드, 멈춘 실행, template이 없는 data.
- `BehaviorTree` 항목: AiController의 StateTree, 대상에 붙은 StateTree, 둘 다 있을 때 앞의 것.
- `Abilities`: 부분마다 줄의 수와 글, 켜고 끄기, 억제된 효과, 끝이 없는 효과, cooldown, 바뀐 수치, 긴 태그 목록의 줄 바꿈, 컴포넌트가 없는 대상, 태그 사전이 없는 World, 할당 실패.
- `SmartObject`: 수, 상태마다의 색, 거리와 시점 밖, 꺼진 객체의 까닭, 쓰는 Actor로 가는 선, 입구의 색, 키 셋의 관계, 쓸 수 없는 filter의 로그가 한 번임, subsystem이 없는 World.
- `Navmesh`: tile의 수, 대상이 바뀔 때의 agent, 고정, 플레이어로 바꾸기, 짓지 않았을 때와 멀 때의 글, 짓는 중인 tile의 수, 지나지 못하는 면의 색, 링크의 호, 할당 실패, navigation이 없는 World.
