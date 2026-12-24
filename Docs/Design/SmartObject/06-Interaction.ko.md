# Smart Object — 6. 상호작용 실행

[목차](README.ko.md)

## 6. SMO6 — GameplayInteractions

예약한 자리로 가서 정의에 적힌 StateTree를 돌리고, 끝나거나 끊기면 자리를 비운다.

UE 5.8 원본: `GI/Private/GameplayInteractionContext.cpp`·`GameplayInteractionStateTreeSchema.cpp`·`AI/AITask_UseGameplayInteraction.cpp`·`StateTree/*.cpp`, `GBS/Private/AI/BTTask_FindAndUseGameplayBehaviorSmartObject.cpp`.

### 6.1 행동 정의와 스키마

`StateTreeInteractionBehavior`(`SmartObjectBehaviorDefinition` 파생)는 `StateTreeReference` 하나를 가진다. 정의를 로드하면 StateTree도 같이 로드된다. 실행 사본(`StateTreeInteractionRuntime`)은 StateTree template, 연결된 에셋의 template 묶음, 바꾼 매개변수를 가진다. tree가 비었거나 스키마가 `InteractionStateTreeSchema`가 아니면 정의 만들기 Error다. UE는 시작할 때 안다. template은 StateTree 12장의 `BuildStateTreeTemplates`로 만든다.

`InteractionStateTreeSchema`의 문맥 data(`AiController` 말고는 이름과 id가 UE와 같다):

| 이름 | 형식 |
|---|---|
| `Actor` | `contextActorClass`(기본 Actor) — 사용자 |
| `SmartObjectActor` | `smartObjectActorClass`(기본 Actor) — 객체의 주인 |
| `SmartObjectClaimedHandle` | `SmartObjectClaimHandle` |
| `SlotEntranceHandle` | `SmartObjectEntranceHandle` |
| `AbortContext` | `InteractionAbortContext{InteractionAbortReason reason}` |
| `AiController` | `AiController` — 사용자를 조종하는 AI. 없을 수 있다(Optional). AI task 노드를 쓰려고 Rocks가 더했다 |

노드는 표준 노드 다섯 종류와 AI task·condition을 받는다(`StateTreeAiComponentSchema`와 같다). 상호작용 노드의 기반 `InteractionTask`·`InteractionCondition`은 이 스키마의 tree에만 놓을 수 있다. 다른 스키마는 task의 형식을 가리지 않으므로, 노드가 `StateTreeNode::RequiredSchema`(StateTree 6.2절)로 직접 막는다.

### 6.2 실행

`InteractionRunner`가 template·instance data·문맥 값을 가지고 `Activate`·`Tick`·`Deactivate`·`SendEvent`를 한다(UE `FGameplayInteractionContext`).

- 시작 값은 `InteractionSetup`(사용자 Actor, 예약, 들어온 입구, `OccupySlot`의 결과)이다. 입구로 오지 않았으면 입구는 빈 값이다.
- `Activate`: 문맥 Actor의 클래스를 확인하고(사용자나 객체의 주인이 없으면 실패다), 자리 값에 `InteractionSlotUser{actor}`를 두고, tree를 시작한다. 이미 돌면 `Busy`다.
- `Deactivate`: tree를 멈춘다. `AbortContext`의 까닭은 멈추기 전에 넣으므로 나가는 노드가 읽는다. 자리 값의 사용자를 지운다.
- 노드 콜백 안에서 부르면 멈추기는 StateTree의 미룬 Stop으로 가고, `Deactivate`는 거짓(아직 멈추지 않음)이다. 시작과 Tick은 `Busy`다. 갱신 안에서 미룬 것은 그 `Activate`·`Tick`의 결과(`Stopped`)로 알 수 있다. 갱신 밖의 콜백(약한 문맥의 `Run`)에서 미룬 것은 그 `Run`이 끝날 때 멈추고, `Activate`에 준 `StoppedDelegate`를 한 번 부른다.
- 여러 번 멈추면 첫 까닭이 남는다.
- 난수 seed는 사용자의 entity id와 예약의 사용자 번호로 정한다. 같은 World를 같은 순서로 돌리면 같은 값이다.
- 사용자나 객체의 주인이 없어지는 중에도 나가는 노드는 그 Actor를 볼 수 있다. `StateTreeWorldAccess`의 owner를 사용자 Actor로 두고, 멈출 때 `BeginExit(객체의 주인)`을 부른다.
- 사용자가 이미 없어졌으면 나가는 노드를 부르지 못한다. 자리에 해 둔 것도 되돌리지 못하므로, 쓰는 쪽은 사용자 Actor가 없어지기 전에 `Deactivate`를 부른다.
- 도는 동안 문맥 Actor나 노드가 바라는 외부 data가 없어지면 그 `Tick`이 Warning을 남기고 tree를 멈춘 뒤 `Failed`로 끝난다. 까닭은 객체의 주인이 없어졌으면 `SlotInvalidated`, 사용자면 `External`, 그 밖이면 `None`이다.

중단 까닭 `InteractionAbortReason`: `None`, `External`(쓰는 쪽이 멈춤), `SlotInvalidated`(자리가 없어지거나 빼앗김). UE 이름은 `ExternalAbort`·`InternalAbort`다.

### 6.3 AI task

`AiTaskUseSmartObject`(`AiTask` 파생, 우선순위 High). 설정(`UseSmartObjectSetup`): `claim`, `moveTo`(`SmartObjectMoveTarget` — `None`·`Slot`·`Entrance`), `lockAiLogic`(참), 입구 요청 값. 입구 요청은 기본으로 사용자에게 가장 가까운 입구를 고른다. behavior tree 노드처럼 다른 길로 만든 task는 `SetUp`으로 설정한다.

1. 활성화: 예약이 유효한지 보고 무효화 구독을 둔다. 시작을 기다리는 동안 예약이 풀렸으면 까닭 `SlotInvalidated`로 끝난다.
2. `Entrance`(기본)면 5장으로 입구를 찾아 간다. 들어갈 입구가 하나도 적혀 있지 않으면 자리 위치로 간다. 입구가 있는데 모두 무효면 가지 못한 것(`moveToFailed`)이다. 이동은 `AiTaskMoveTo`(경로 찾기, 부분 경로 없음)다.
3. 도착하면 `OccupySlot<StateTreeInteractionBehavior>` 뒤 `InteractionRunner`를 시작한다. 입구로 갔으면 `SlotEntranceHandle`에 그 입구가 든다.
4. Tick마다 tree를 돌리고, 끝나면 task를 끝낸다.
5. 끝날 때는 아래 순서다. 성공은 tree가 Succeeded로 끝났고 중단이 없을 때다.

끝내는 순서:

1. "끝내는 중" 표시를 켠다. 이 뒤의 `EndTask`·`ExternalCancel`·`RequestAbort`·무효화 알림은 아무것도 하지 않는다.
2. 결과를 정한다. 실행 중이던 tree는 중단 까닭을 넣고 멈춘다. 이때 예약은 아직 유효해서 나가는 노드가 자리를 읽고 고친다.
3. 이동 task를 취소하고, 무효화 구독을 지우고, 자리를 비운다.
4. 기반의 `OnDestroy`를 부른다. `GameplayTask`는 재정의가 기반을 먼저 부르라고 하지만 여기서는 예외다. 기반이 component에 알리면 behavior tree 노드가 바로 끝나므로, 그 전에 결과와 자리가 정해져 있어야 한다(UE도 기반을 마지막에 부른다).
5. 중단 없이 이동만 실패했으면 `moveToFailed`, 이어서 `succeeded` 또는 `failed`, 끝으로 `finished`를 보낸다.

tree를 갱신하는 중에 온 중단(노드 안의 `RequestAbort`, 객체 파괴, 취소)은 까닭만 적고, 갱신이 끝난 뒤 위 순서를 돌린다. 그때까지 task는 자신을 붙잡으므로 component가 없어져도 살아 있다. 무효화 알림만은 기다릴 수 없다: subsystem이 알림 뒤 자리를 비운다. 그래서 갱신 중에 온 무효화만은 나가는 노드가 옛 예약을 보고, 3의 해제는 건너뛴다. 갱신 밖에서 온 무효화는 알림 안에서 바로 끝나므로 예약이 아직 유효하다.

무효화 알림이 오면 까닭은 `SlotInvalidated`, `RequestAbort()`는 `External`이다. 시작하는 중에 끝난 tree도 같은 순서로 끝난다.

멈춤(Pause): 이동과 tree의 Tick을 멈추고 예약은 유지한다. 다시 시작(Resume)하면 이어서 한다. 이동 task는 자원(Movement)이 달라서 저절로 멈추지 않으므로 경로 추종을 직접 멈추고 잇는다. 멈춘 동안 이동이 끝났으면 다시 시작한 뒤의 Tick이 결과를 본다. 밖에서 취소한 이동 task는 끝 알림을 보내지 않으므로 이것도 Tick이 본다.

자리를 비우는 책임은 task에 있다. UE는 활성화하지 않은 task가 버려지면 예약이 남는다. Rocks는 두 길을 모두 막는다: 만들 때 task component를 얻지 못하면(`HasWorld()`가 거짓) 바로 예약을 풀고 실패를 돌려준다. `SetUp`이 실패하면 예약은 부른 쪽에 남는다. 활성화 전에 버려진 task는 `OnDestroy`가 불리지 않으므로 소멸자가 `HasWorld()`일 때 예약을 푼다.

### 6.4 behavior tree task

`BtTaskFindAndUseSmartObject`: `activityRequirements`(`TagQuery`), `claimPriority`(Normal), `eqsRequest`(선택, 기본 실행 방식은 `AllMatching`), `radius`(500), `moveTo`. 이 task는 AI의 판단을 잠그지 않는다(`lockAiLogic` 거짓). 잠그면 이 노드를 돌리는 트리까지 멈춘다.

- 찾기 filter에 `behaviorClasses`(`StateTreeInteractionBehavior`), `claimPriority`, `activityRequirements`를 넣는다. 예약의 사용자 값은 `SmartObjectActorUser{Pawn}`이다.
- EQS 질의가 있으면 돌려서 결과 순서대로 예약을 시도한다. 결과 형식은 7.1절의 Smart Object item이어야 한다(아니면 Error 뒤 실패). 예약하기 전에 그 자리에 위 행동이 있는지 본다. `activityRequirements`는 보지 않는다. 활동은 질의의 생성기가 거른다(UE와 같다).
- 밖에서 중단한 질의도 실패로 끝낸다. UE는 이때 노드가 끝나지 않고 남는다.
- 예약 event를 받은 쪽이 트리를 멈출 수 있으므로, 질의가 끝난 뒤에는 예약하고 나서 노드의 memory를 다시 찾는다. 없으면 예약을 푼다.
- 없으면 Pawn 위치 ± radius 상자에서 찾아 순서대로 시도한다. 사용자 태그는 `FindTagOwner`로 Pawn, 거기 붙은 컴포넌트, 그 PlayerState에서 찾는다.
- 처음 예약한 자리로 6.3절 task를 만든다. 하나도 예약하지 못하면 실패다.
- task의 끝이 노드의 성공·실패다(`DetermineGameplayTaskResult`를 재정의한다). 노드를 중단하면 질의나 task를 취소한다. 기반의 `waitForGameplayTask`는 쓰지 않는다. 노드가 끝나면 노드의 task도 끝나므로 기다리지 않는 자리 쓰기는 없다. 끄면 만들 때 Warning을 남긴다.

UE의 이 노드는 끝 알림을 따로 받지 않아서, 이동이나 사용이 실패해도 기본 동작(`UBTTaskNode::OnGameplayTaskDeactivated`)대로 성공으로 끝난다. Rocks는 task의 결과를 그대로 준다.

### 6.5 StateTree 노드

모두 `InteractionTask`·`InteractionCondition` 파생이고 Tick하지 않는다(UE와 같다).

| Rocks | 하는 일 |
|---|---|
| `FindSlotTask` | 연결 태그나 활동 태그로 같은 객체의 다른 자리를 찾는다. 활동 태그는 객체와 합치지 않은 자리 자신의 태그로 본다. 못 찾으면 실패 |
| `FindSlotEntranceTask` | 5장으로 입구를 찾아 transform과 태그를 내보낸다 |
| `GetSlotEntranceTagsTask` | 입구 handle의 태그 |
| `GetSlotActorTask` | 그 자리를 쓰는 Actor. `failIfNotFound`(참) |
| `ModifySlotTagTask` | 들어갈 때·나올 때·성공이나 실패로 나올 때 자리 태그를 더하거나 뺀다. 기본은 들어갈 때 하고 나올 때 되돌린다 |
| `SetSlotEnabledTask` | 같은 시점 규칙으로 자리를 켜거나 끈다 |
| `SendSlotEventTask` | 자리에 event를 보낸다 |
| `ListenSlotEventsTask` | 자리의 event를 tree event로 넘긴다 |
| `SyncSlotTagStateTask` | 지켜보는 태그가 없어지거나 들어갈 때 이미 없으면 중단 event를 자리와 tree 양쪽에 한 번 보낸다. 나갈 때 아직 보내지 않았으면 보낸다 |
| `SyncSlotTagTransitionTask` | 상대 자리가 From 태그를 달면 자리에, To 태그를 달면 tree에 전환 event를 보낸다. 들어갈 때의 태그도 To, From 순서로 본다 |
| `SlotTagsMatchCondition`·`SlotTagQueryCondition`·`IsSlotHandleValidCondition` | 자리의 활동 태그나 실행 태그(기본) 비교, handle 확인. 없어진 자리는 `invert`여도 거짓이다(handle 확인은 뒤집는다) |

`ModifySlotTagTask`·`SetSlotEnabledTask`·`SendSlotEventTask`는 `handleExternalStopAsFailure`(참)를 가진다. 밖에서 멈춘 tree를 실패로 볼지 정한다. `SendSlotEventTask`는 `triggerOnReselect`(참)도 가진다.

`ModifySlotTagTask`의 Add는 이미 있던 태그를 나올 때 지우지 않는다. 실제로 더했을 때만 되돌린다. UE는 Remove만 그렇게 한다.

공통 규칙:

- 자리가 비었으면 Error, 없어졌으면 Warning 뒤 실패다. `SendSlotEventTask`는 그때도 상태를 이어 간다(UE). 나갈 때 자리가 이미 없으면 `ModifySlotTagTask`·`SetSlotEnabledTask`는 아무 일도 하지 않는다.
- 태그가 비면 컴파일 Error다. `SendSlotEventTask`는 태그와 payload가 모두 비었을 때만 그렇다.
- 나갈 때 일하는 시점이면 나가기 전에 binding을 다시 읽는다. UE는 `OnExitState`만 그렇게 해서, 성공·실패 시점의 노드가 옛 자리를 쓴다. 되돌리는 시점은 들어갈 때의 자리를 쓴다.
- 태그를 지켜보는 노드는 event의 태그가 아니라 자리의 지금 태그를 본다. `SyncSlotTagStateTask`는 지켜보는 태그의 하위가 하나라도 남아 있으면 중단하지 않는다. `SyncSlotTagTransitionTask`는 먼저 구독한 뒤 상대에게 event를 보낸다. 그 event의 답으로 To 태그가 바로 붙어도 놓치지 않는다(UE는 놓친다).

event 구독은 자리 단위로 풀고, 노드가 나간 뒤 온 event는 약한 문맥이 거른다.

### 6.6 시험

- 끝까지: 찾기 → 예약 → 입구로 이동 → 앉기 StateTree → 성공 → 자리가 빈다. 가짜 이동이 아니라 실제 navmesh 장면으로 한 번 한다.
- 끊기: 이동 중과 실행 중에 각각 객체 파괴, 레벨 언로드, 더 높은 우선순위의 예약, `RequestAbort`, Pawn 파괴, behavior tree 중단. 모두 자리 상태와 `AbortContext`, 끝 알림의 순서와 수를 본다.
- tree 노드 안의 `RequestAbort`·객체 파괴·`ExternalCancel`. behavior tree 노드가 끝날 때 자리는 이미 비었고 결과가 맞다.
- 활성화하지 않고 버린 task와, 만들기에 실패한 task가 예약을 푼다. 시작하는 중에 끝난 tree. 멈췄다 다시 시작.
- 다른 행동만 있는 자리는 behavior tree task가 예약하지 않는다.
- 두 사용자의 동기화: `SyncSlotTagTransitionTask` 둘로 악수 순서를 맞춘다.
- 노드마다 시점 다섯 가지, handle이 옛것일 때 실패.
- 스키마가 다른 StateTree의 정의는 만들기가 실패한다.
- behavior tree task가 Smart Object item을 내는 EQS 질의로 자리를 고르는 길은 그 생성기가 생기는 SMO7에서 시험한다. 여기서는 다른 item을 거절하는 것까지 본다.
