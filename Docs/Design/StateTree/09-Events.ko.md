# StateTree — 9. event·지연·delegate(SR3)

[목차](README.ko.md)

## 9. event·지연·delegate(SR3)

UE 5.8 원본을 대조했다. 이 장의 `:줄`은 아래 파일의 줄이다.

- `ST/Public/StateTreeEvents.h`, `ST/Private/StateTreeEvents.cpp`(대기열).
- `ST/Private/StateTreeExecutionContext.cpp`: `SendEvent`(`:918`), `GetTriggerTransitionEvent`(`:170`), event 자리 읽기(`:2817-2846`), `CaptureNewStateEvents`(`:3545-3632`), `RequestTransitionInternal`의 소비(`:5648-5660`), `TriggerTransitions`(`:5734-6386`), `SelectStateInternal`의 필요 event(`:7205-7418`), `SelectStateInternal_TryFollowTransitions`(`:8150-8285`).
- `ST/Private/StateTreeTypes.cpp`: `DoesEventMatchDesc`(`:249`).
- `STE/Private/StateTreeCompiler.cpp`: 필요 event(`:1207-1232`), OnEvent 전환(`:1696-1742`).
- `STE/Private/StateTreeEditorData.cpp`: `GetAccessibleStructsInExecutionPath`(`:361`).

### 9.1 SR3 나눔과 범위

| 단계 | 내용 | 절 |
|---|---|---|
| SR3a | event: 값과 대기열, `SendEvent`, OnEvent 전환, 상태의 필요 event, 소비, event를 소스로 하는 binding, event가 있을 때만 도는 task Tick | 9.2–9.8 |
| SR3b | 전환 지연과 실행 난수(`RandomSeed` — SRD35). 지연이 붙잡은 event | SR3b 착수 때 |
| SR3c | delegate(dispatcher·listener·OnDelegate 전환) | SR3c 착수 때 |
| SR3d | 약한 실행 문맥(비동기 event·전환 요청·끝내기, property ref의 콜백 밖 사용), 일정 tick(`GetNextScheduledTick`·다음 Tick 예약) | SR3d 착수 때 |

SR3a 범위 밖:
- 여러 tree가 대기열 하나를 나누는 것(UE `SharedEventQueue`)과 "다음 판정까지 남기기" 범위(UE `FEventsPendingForNextTransitionProcessingScope`)는 SR5다. 쓰는 곳이 RunParallel task 하나다.
- UE CVar 둘(`TargetStateRequiresTheSameEventForStateSelectionAsTheRequestedTransition`·`CaptureStateEventPayloadForSustainedState`)은 두지 않는다. UE 기본값의 동작만 있다.

### 9.2 event 값

```cpp
// event 하나다(UE FStateTreeEvent).
ROCKS_STRUCT()
struct StateTreeEvent {
    ROCKS_PROPERTY() tags::Tag tag;             // 종류
    ROCKS_PROPERTY() InstancedStruct<> payload; // 선택 — 담긴 struct
    ROCKS_PROPERTY() Name origin;               // 선택 — 보낸 쪽
};

// 받는 event의 서술이다(UE FStateTreeEventDesc). 태그와 payload 형식 중 하나는 있어야 한다.
ROCKS_STRUCT()
struct StateTreeEventDesc {
    ROCKS_PROPERTY(Edit) tags::Tag tag;
    ROCKS_PROPERTY(Edit) Guid payloadType;          // 비면 형식을 보지 않는다
    ROCKS_PROPERTY(Edit) bool consumeEventOnSelect = true;
};
```

- 대기열·선택 결과·활성 상태는 event를 `StateTreeSharedEvent`(`SharedPtr<const StateTreeEvent>`)로 나눠 가진다. 보낸 뒤에는 아무도 바꾸지 않는다.
- payload는 `InstancedStruct` 담기 조건을 지키므로 강한 객체 참조가 없다. 그래서 GC가 event를 따라갈 일이 없다(UE는 `AddStructReferencedObjects`가 필요하다).
- payload의 allocator와 형식 등록은 event를 가진 instance data보다 오래 살아야 한다.

**서술 판정**(UE `DoesEventMatchDesc`): 다음이 모두 참이면 맞는다.
1. 서술에 태그가 있으면 event 태그가 같은 id이거나 태그 사전에서 그 하위 태그다. event에 태그가 없으면 맞지 않는다.
2. 서술에 payload 형식이 있으면 event payload가 그 형식이거나 파생이다.

### 9.3 에셋과 컴파일

| 에셋 칸 | 뜻 |
|---|---|
| `StateTreeTransition::requiredEvent` | OnEvent 전환이 기다리는 event 서술 |
| `StateTreeState::hasRequiredEventToEnter`, `requiredEventToEnter` | 이 상태에 들어가는 데 필요한 event 서술 |

| 규칙 | 진단(Error) |
|---|---|
| 필요 event가 켜졌는데 서술이 비었다 | `State Tree ({Asset}) {Where}: event is marked as required, but isn't set up` |
| OnEvent 전환의 서술이 비었다 | `State Tree ({Asset}) {Where}: On Event transition requires at least tag or payload to be set up` |
| 서술의 payload 형식이 등록된 struct가 아니다 | `State Tree ({Asset}) {Where}: event payload type ({Id}) is not a registered struct` |
| OnEvent 전환의 대상 상태에도 필요 event가 있는데 둘이 같이 맞을 수 없다. 둘 다 태그가 있으면 같은 태그여야 하고, 둘 다 payload 형식이 있으면 상태 쪽이 전환 쪽의 파생이거나 같아야 한다(UE `IsSubsetOfAnotherDesc` — 하위 태그도 거부한다) | `State Tree ({Asset}) {Where}: On Event transition to '{Target}' will never succeed as transition and state required events are incompatible` |

- 3.5절의 OnEvent `Unsupported`를 없앤다. OnDelegate(SR3c)와 지연(SR3b)은 그대로 거부한다.
- 압축 전환·상태에 서술을 둔다. payload 형식은 lease로 붙잡는다(`BindingTypes()`).
- 상태 마커 `hasEventTriggerTransitions`(켜진 전환만), `hasTickTasksOnlyOnEvents`·`cachedRequestTickOnlyOnEvents`(4.10절 표의 OnlyOnEvents 판)와 전역 task의 같은 마커를 더한다. `cachedRequest…`는 SR3d가 쓴다.
- 태그가 있는 서술이 하나라도 있으면 `NeedsTagDictionary()`가 참이다. 꺼진 전환과 꺼진 상태의 서술도 센다(실행 중 켜기는 없지만 판정이 단순하다). 그런 template을 사전 없이 Start하면 Error 뒤 Failed다(SRD6).

### 9.4 event binding 소스

| 소스 | binding id | 볼 수 있는 대상 | 자리 |
|---|---|---|---|
| 상태 event | `StateTreeEventSourceId(상태 id)` | 그 상태의 enter condition·task·전환 condition, 자손 상태의 노드·매개변수. 그 상태 자신의 매개변수는 볼 수 없다(event를 고르기 전에 복사한다) | `StateEventData`(상태 handle) |
| 전환 event | `StateTreeEventSourceId(전환 id)` | 그 OnEvent 전환의 condition | `TransitionEventData`(전환 번호) |

- `StateTreeEventSourceId`는 id에 고정 상수를 XOR한 값이다(UE `GetEventID`는 id와 이름 해시를 섞는다). 서로 다른 id는 서로 다른 값이 된다. id 중복 검사(3.7절 8)에 이 값도 넣는다. 필요 event가 꺼진 상태와 OnEvent가 아닌 전환은 소스가 없다.
- root 형식은 `StateTreeEvent`다. payload 멤버 경로는 `payload` 세그먼트의 `instancedType`으로 내려간다. 컴파일은 서술의 payload 형식이 `instancedType`이거나 그 파생인지 본다. 아니면(서술에 형식이 없는 것 포함) Error `State Tree ({Asset}) {Owner}: event payload of {Source} is not known to be {Type}`다. 그 경로는 실행 중에 풀린다는 보장이 없다.
- event는 읽기 전용이다. 출력 binding의 소스가 event면 Error `... output binding can not write to event {Source}`다.
- property ref는 event를 가리킬 수 있다(8.7절 접근 표에 두 소스를 더한다 — UE도 받는다). `TryRead`만 되고, `TryWrite`는 `Unsupported`, `GetMutablePtr`는 null이다(SRD63).

### 9.5 대기열과 보내기

`StateTreeEventQueue`(instance data 멤버): event와 순번을 보낸 순서로 담는다.

| 함수 | 뜻 |
|---|---|
| `StateTreeExecutionContext::SendEvent(tag, InstancedStruct<>&& payload, Name origin) → bool` | event를 만들어 넣는다. 넣지 못하면 거짓이다 |
| `StateTreeExecutionContext::ForEachEvent(fn)` | 지금 있는 event를 보낸 순서로 돈다. `fn(const StateTreeSharedEvent&)`은 `StateTreeLoopEvents`(Next·Break·Consume)를 돌려준다 |
| `StateTreeExecutionContext::ConsumeEvent(event) → bool` | 그 event를 대기열에서 뺀다(없으면 거짓) |

- 태그도 payload도 없는 event는 Error `State Tree ({Asset}) an event with an invalid tag and payload has been sent, this is not allowed` 뒤 버린다.
- 64개가 차 있으면 Error `State Tree ({Asset}) too many events sent, dropping event {Tag}` 뒤 버린다(SRD8). 할당 실패도 Error 뒤 버린다. tree는 계속한다.
- 실행 중이 아닐 때도 넣을 수 있다(UE와 같다). 다만 Start가 대기열을 비우므로 Start 전에 보낸 event는 사라진다. Stop도 비운다.
- event 순회는 배열 사본을 만들지 않는다. 시작할 때 마지막 순번을 적어 두고, 그 순번까지의 event를 "앞 순번 다음 것"으로 찾는다. 그래서 콜백이 event를 보내거나 소비해도 안전하다. 새로 보낸 것은 이번 순회에 들지 않고, 이미 소비된 것은 건너뛴다.
- 빼기는 남은 순서를 지킨다(UE는 `RemoveAllSwap`이라 순서가 바뀐다 — SRD62).
- 비우는 때는 전환 판정 함수(4.11절)가 끝날 때다(UE `:5774`). 판정 뒤 들어가기에서 보낸 event는 남아서 같은 Tick의 다음 판정 반복이나 다음 Tick이 본다.

### 9.6 전환 판정(4.11절에 더함)

- 처리기 모으기: 상태 처리기는 tick 전환이 있거나, 전환 task가 있거나, **event가 있고 `hasEventTriggerTransitions`** 일 때 넣는다. event 여부는 대기 요청을 소비한 뒤에 읽는다. 전환 task가 event를 보낼 수 있으므로 전환 task가 있는 상태는 늘 넣는다(지금과 같다).
- OnEvent 전환: 서술에 맞는 event마다 보낸 순서로
  1. 지금 전환 event를 그것으로 두고 condition을 평가한다(전환 event binding이 읽는다).
  2. 통과하면 그 event를 선택 인자에 넣어 전환을 요청한다.
  3. 요청이 성공하면 `consumeEventOnSelect`일 때 그 event를 소비하고 다음 전환으로 간다. 실패하면 다음 event로 간다.
- 요청이 성공하면 선택된 상태들의 event도 그 상태의 `consumeEventOnSelect`에 따라 소비한다. 뒤에 더 높은 우선순위 요청이 이 요청을 덮어도 소비한 event는 돌아오지 않는다(UE `:5646` 주석과 같다).

### 9.7 상태 선택(4.8절에 더함)

상태를 걷기에 넣고 매개변수를 복사한 뒤, 필요 event가 있는 상태는 enter condition 앞에서 event를 정한다.

1. 이 상태가 요청의 대상 그 자체이고 요청이 event를 가졌고 그 event가 서술에 맞으면 그것 하나만 쓴다.
2. 아니면 대기열에서 서술에 맞는 event를 보낸 순서로 하나씩 쓴다.
3. 맞는 것이 없으면 이 상태는 고를 수 없다. 단 선행 조건을 보지 않는 조상(`checkPrerequisitesWhenActivatingChildDirectly`가 꺼짐)이면 event 없이 이어 간다.

event마다 enter condition을 보고 자식 걷기까지 한다. 실패하면 다음 event로 다시 한다. 상태 id와 매개변수 복사는 한 번뿐이다.

- 선택 결과에 상태마다 event 칸을 둔다(선택 경로와 같은 번호, 고정 8칸). 걷기를 되돌릴 때 칸도 비운다.
- 소스 공통 조상으로 그대로 남는 상태는 event를 다시 보지 않는다.
- TryFollowTransitions: OnEvent 전환을 따라간다. 바깥 요청이 event를 가졌으면 그 event 하나만, 아니면 대기열의 맞는 event를 보낸 순서로 쓴다. 바깥 event를 쓸 때는 서술을 다시 보지 않는다(UE `:176-179`). 고르기에 성공하면 `consumeEventOnSelect`일 때 바로 소비한다(UE `:8264`).

**들어가기**: 새로 들어가는 상태와, 대상 이후에 유지되는 상태는 선택 결과의 event를 활성 event 칸으로 옮긴다. 대상 앞에서 유지되는 상태는 가지고 있던 event를 그대로 둔다. 활성 event 칸은 활성 상태 번호로 가리키는 고정 8칸이고(자리 배열을 쓰지 않는다 — SRD61), 나갈 때 비운다. 나가는 task와 나가는 동안의 condition은 옛 event를 읽는다.

**event 소스 읽기**: 상태 event는 선택 중이면 선택 경로의 event를 먼저 보고, 없으면 활성 칸을 본다. 전환 event는 지금 평가 중인 전환의 것이다. event가 없으면 소스 자리 무효다(그 복사만 빠진다 — 7.9절).

### 9.8 task Tick

`ShouldCallTick()`이 거짓이고 `ShouldCallTickOnlyOnEvents()`가 참인 task는 부르는 순간 대기열에 event가 있을 때만 Tick을 받는다. 상태·전역 묶음을 돌지는 `hasTickTasks || (event 있음 && hasTickTasksOnlyOnEvents)`로 정한다. 앞 task가 event를 보내면 같은 Tick의 뒤 task가 본다(UE `:4961`은 task마다 읽는다).

### 9.9 시험

| 시험 | 내용 |
|---|---|
| `StateTreeEventQueue_*` | 순서, 64개 상한, 빈 event 거부, 할당 실패, 순회 중 보내기·소비, 남은 순서 |
| `StateTreeEvents_Compile*` | 진단 표의 줄마다 양성·음성(같은 태그·하위 태그·파생 payload), event 소스를 볼 수 있는 대상 표(양성·음성), payload 형식 보장, 출력 binding·property ref, 사전 필요 마커, 결정적 결과 |
| `StateTreeEvents_Transition*` | 태그(같음·하위·상위·없음)와 payload(같음·파생·다름), condition이 event마다 다른 값을 봄, 소비 켬·끔, 우선순위, 잎과 뿌리 순서, None 대상, 덮인 요청의 소비, 판정 뒤 비움, 들어가기에서 보낸 event가 다음 판정에 보임 |
| `StateTreeEvents_Selection*` | 전환의 event를 대상 상태가 씀, 맞지 않으면 대기열, 자식은 대기열만, 여러 event를 차례로 시도, 선행 조건 끈 조상, 되돌린 걷기가 event를 남기지 않음, 유지되는 상태의 새 event와 대상 앞 상태의 옛 event, TryFollowTransitions |
| `StateTreeEvents_Tick*` | OnlyOnEvents task, 앞 task가 보낸 event, 전역 task, `ForEachEvent` 소비 |
| `StateTreeEvents_Start*` | 사전 없음(`NotReady` — Error 뒤 Failed), Start·Stop이 비움, 콜백 밖 보내기 |

### 9.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD61 | 활성 상태의 event는 instance 자리가 아니라 활성 상태 번호의 고정 칸에 둔다 | event는 노드 instance처럼 기본값을 복사해 만드는 값이 아니라 나눠 가진 값이다. 자리로 두면 자리 번호와 형식 표에 특별한 경우가 생긴다. 3.8절의 "SR3 필요 event 자리"를 없앤다 |
| SRD62 | 대기열은 보낸 순서를 늘 지킨다 | UE는 하나를 소비하면 마지막 event가 그 자리로 온다. 같은 입력에서 어느 event가 이기는지 설명하기 어렵다 |
| SRD63 | event는 보낸 뒤 바뀌지 않는다. property ref로도 쓸 수 없다 | UE 주석도 읽기 전용이라고 적는다(`:2821`). UE는 쓰기를 막지 못해 상태마다 사본을 만드는데(`:3611`), 사본이 안 만들어지는 길에서는 다른 상태가 바뀐 값을 본다 |
| SRD64 | event 소스 id는 상태·전환 id에서 계산한다 | UE와 같다. 에셋 칸을 더하면 복제·import 때 맞춰야 할 id가 하나 더 생긴다 |
