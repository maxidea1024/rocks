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
| SR3b | 전환 지연과 실행 난수(`RandomSeed` — SRD35). 지연이 붙잡은 event | 9.11 |
| SR3c | delegate(dispatcher·listener·OnDelegate 전환·task 완료 알림) | 9.12 |
| SR3d | 약한 실행 문맥(비동기 event·전환 요청·끝내기, property ref의 콜백 밖 사용), 일정 tick(`GetNextScheduledTick`·다음 Tick 예약) | 9.13 |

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
- OnEvent를 다른 trigger와 섞은 전환은 `Unsupported`다(`trigger OnEvent combined with another trigger`). UE 편집기는 trigger를 하나만 고르게 하므로 섞인 값의 규칙이 없다.
- 압축 전환·상태에 서술을 둔다. payload 형식은 lease로 붙잡는다(`BindingTypes()`).
- 상태 마커 `hasEventTriggerTransitions`(켜진 전환만), `hasTickTasksOnlyOnEvents`·`cachedRequestTickOnlyOnEvents`(4.10절 표의 OnlyOnEvents 판)와 전역 task의 같은 마커를 더한다. `cachedRequest…`는 SR3d가 쓴다.
- 태그가 있는 서술이 하나라도 있으면 `NeedsTagDictionary()`가 참이다. 태그 condition도 켠다(11.10절). 꺼진 전환과 꺼진 상태의 서술도 센다(실행 중 켜기는 없지만 판정이 단순하다). 그런 template을 사전 없이 Start하면 Error `State Tree ({Asset}) needs a tag dictionary to match tags (NotReady)` 뒤 Failed다(SRD6). 문맥은 부를 때마다 새로 만들 수 있으므로 Tick과 Stop, 실행 중인 tree의 다시 Start도 같은 검사를 한다. 이때 tree는 그대로 두고 Failed만 돌려준다. 약한 문맥의 `Run`은 거짓이다(11.10절).

### 9.4 event binding 소스

| 소스 | binding id | 볼 수 있는 대상 | 자리 |
|---|---|---|---|
| 상태 event | `StateTreeEventSourceId(상태 id)` | 그 상태의 enter condition·task·전환 condition, 자손 상태의 노드·매개변수. 그 상태 자신의 매개변수는 볼 수 없다(event를 고르기 전에 복사한다) | `StateEventData`(상태 handle) |
| 전환 event | `StateTreeEventSourceId(전환 id)` | 그 OnEvent 전환의 condition | `TransitionEventData`(전환 번호) |

- `StateTreeEventSourceId`는 id에 고정 상수를 XOR한 값이다(UE `GetEventID`는 id와 이름 해시를 섞는다). 서로 다른 id는 서로 다른 값이 된다. 이 값은 id 표에 넣지 않는다: 소스를 찾을 때 한 번 더 XOR해 상태·전환 id를 얻고 그 표에서 찾는다. 필요 event가 꺼진 상태와 OnEvent가 아닌 전환은 소스가 없다. 이 값이 다른 노드·상태·전환 id와 겹치면 3장의 id 중복 진단과 같은 Error `State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice`다(`{Kind}`는 `state event`나 `transition event`).
- root 형식은 `StateTreeEvent`다. payload 멤버 경로는 `payload` 세그먼트의 `instancedType`으로 내려간다. 컴파일은 서술의 payload 형식이 `instancedType`이거나 그 파생인지 본다. 아니면(서술에 형식이 없는 것 포함) Error `State Tree ({Asset}) {Owner}: event payload of {Source} is not known to be {Type}`다. 그 경로는 실행 중에 풀린다는 보장이 없다.
- event는 읽기 전용이다. 출력 binding의 소스가 event면 Error `... output binding can not write to event {Source}`다.
- property ref는 event를 가리킬 수 있다(8.7절 접근 표에 두 소스를 더한다 — UE도 받는다). `TryRead`만 되고, `TryWrite`는 `Unsupported`, `GetMutablePtr`는 null이다(SRD63). payload에 든 ref를 다시 가리키는 것은 `Unsupported`다(8.7절의 매개변수 묶음 안 ref와 같은 진단).

### 9.5 대기열과 보내기

`StateTreeEventQueue`(instance data 멤버): event와 순번을 보낸 순서로 담는다.

| 함수 | 뜻 |
|---|---|
| `StateTreeExecutionContext::SendEvent(tag, InstancedStruct<> payload = {}, Name origin = {}) → bool` | event를 만들어 넣는다. 넣지 못하면 거짓이다 |
| `StateTreeExecutionContext::ForEachEvent(fn)` | 지금 있는 event를 보낸 순서로 돈다. `fn(const StateTreeSharedEvent&)`은 `StateTreeLoopEvents`(Next·Break·Consume)를 돌려준다 |
| `StateTreeExecutionContext::ConsumeEvent(event) → bool` | 그 event를 대기열에서 뺀다(없으면 거짓) |
| `StateTreeInstanceData::Events()` | 대기열을 읽는다(쓰기는 문맥만) |

- 태그도 payload도 없는 event는 Error `State Tree ({Asset}) an event with an invalid tag and payload has been sent, this is not allowed` 뒤 버린다.
- 64개가 차 있으면 Error `State Tree ({Asset}) too many events sent, dropping event {Tag}` 뒤 버린다(SRD8). 할당 실패도 Error `State Tree ({Asset}) event {Tag} can't be sent: {Code}` 뒤 버린다. tree는 계속한다.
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
- event 후보는 미리 모으지 않고 대기열에서 차례로 찾는다. 그래서 앞 시도의 condition이나 콜백이 소비한 event는 시도하지 않는다. UE는 미리 만든 배열을 돌아 이미 소비된 event도 시도한다. 9.7절의 상태 event도 같다.
- 요청이 성공하면 선택된 상태들의 event도 그 상태의 `consumeEventOnSelect`에 따라 소비한다. 뒤에 더 높은 우선순위 요청이 이 요청을 덮어도 소비한 event는 돌아오지 않는다(UE `:5646` 주석과 같다).

### 9.7 상태 선택(4.8절에 더함)

상태를 걷기에 넣고 매개변수를 복사한 뒤, 필요 event가 있는 상태는 enter condition 앞에서 event를 정한다.

1. 이 상태가 요청의 대상 그 자체이고(대상에서 더 내려가며 고르는 자식은 아니다 — UE `:7213`) 요청이 event를 가졌고 그 event가 서술에 맞으면 그것 하나만 쓴다.
2. 아니면 대기열에서 서술에 맞는 event를 보낸 순서로 하나씩 쓴다.
3. 맞는 것이 없으면 이 상태는 고를 수 없다. 단 선행 조건을 보지 않는 조상(`checkPrerequisitesWhenActivatingChildDirectly`가 꺼짐)이면 event 없이 이어 간다.

event마다 enter condition을 보고 자식 걷기까지 한다. 실패하면 다음 event로 다시 한다. 상태 id와 매개변수 복사는 한 번뿐이다.

- 선택 결과에 상태마다 event 칸을 둔다(선택 경로와 같은 번호, 고정 8칸). 걷기를 되돌릴 때 칸도 비운다.
- 소스 공통 조상으로 그대로 남는 상태는 event를 다시 보지 않는다.
- TryFollowTransitions: OnEvent 전환을 따라간다. 바깥 요청이 event를 가졌으면 그 event 하나만, 아니면 대기열의 맞는 event를 보낸 순서로 쓴다. 바깥 event를 쓸 때는 서술을 다시 보지 않는다(UE `:176-179`). 고르기에 성공하면 `consumeEventOnSelect`일 때 바로 소비한다(UE `:8264`). 따라가며 선택에서 빠진 상태(따라간 상태 자신, 더 높은 우선순위로 덮인 대상)의 event도 전환 요청이 성공하면 그 상태의 `consumeEventOnSelect`에 따라 소비한다(UE `:8258`은 `SelectionEvents`를 비우지 않는다). 걷기를 되돌리면 이 목록도 되돌린다. 목록 할당이 실패하면 Error 뒤 `requestedStop = Failed`다(SRD26).
- Start의 첫 선택은 상태의 필요 event를 소비하지 않는다(UE와 같다). 그 event는 첫 Tick의 판정까지 남아 같은 event를 기다리는 전환이 다시 쓴다. 따라간 OnEvent 전환의 소비는 Start에서도 일어난다.
- 대상 앞에서 유지되지만 소스 공통 조상이 아닌 상태는 event를 새로 고르고 소비도 한다. 고르는 동안의 condition과 매개변수 복사는 새 event를 읽고, 들어간 뒤에는 쥐고 있던 옛 event를 읽는다. 그래서 유지되는 상태의 매개변수(event마다 활성 자리에 복사한다 — 8.6절)가 그 조상의 활성 event와 다를 수 있고, 시도가 모두 실패해도 마지막에 시도한 event의 값이 남는다. 활성 자리에 바로 복사하는 것은 UE와 같다(`:7202`).

**들어가기**: 새로 들어가는 상태와, 대상 이후에 유지되는 상태는 선택 결과의 event를 활성 event 칸으로 옮긴다. 대상 앞에서 유지되는 상태는 가지고 있던 event를 그대로 둔다. 활성 event 칸은 활성 상태 번호로 가리키는 고정 8칸이고(자리 배열을 쓰지 않는다 — SRD61), 나갈 때 비운다. 나가는 task와 나가는 동안의 condition은 옛 event를 읽는다.

**event 소스 읽기**: 상태 event는 선택 중이면 선택 경로의 event를 먼저 보고, 없으면 id가 같은 활성 칸을 본다. 같은 상태의 옛 instance가 쥔 event는 보지 않는다(8.6절 매개변수와 같은 규칙 — UE `:2831`은 handle로 찾아 옛 event를 준다). 전환 event는 지금 평가 중인 전환의 것이다. event가 없으면 소스 자리 무효다(그 복사만 빠진다 — 7.9절).

### 9.8 task Tick

`ShouldCallTick()`이 거짓이고 `ShouldCallTickOnlyOnEvents()`가 참인 task는 부르는 순간 대기열에 event가 있을 때만 Tick을 받는다. 상태·전역 묶음을 돌지는 `hasTickTasks || (event 있음 && hasTickTasksOnlyOnEvents)`로 정한다. 앞 task가 event를 보내면 같은 Tick의 뒤 task가 본다(UE `:4961`은 task마다 읽는다).

### 9.9 시험

| 시험 | 내용 |
|---|---|
| `StateTreeEventQueue_*` | 순서, 64개 상한, 빈 event 거부, 할당 실패, 순회 중 보내기·소비, 남은 순서 |
| `StateTreeEvents_Compile*` | 진단 표의 줄마다 양성·음성(같은 태그·하위 태그·파생 payload), event 소스를 볼 수 있는 대상 표(양성·음성), payload 형식 보장, 출력 binding·property ref, 사전 필요 마커, payload 안의 ref, 결정적 결과 |
| `StateTreeEvents_Transition*` | 태그(같음·하위·상위·없음)와 payload(같음·파생·다름), condition이 event마다 다른 값을 봄, 소비 켬·끔, 우선순위, 잎과 뿌리 순서, None 대상, 덮인 요청의 소비, 판정 뒤 비움, 들어가기에서 보낸 event가 다음 판정에 보임 |
| `StateTreeEvents_Selection*` | 전환의 event를 대상 상태가 씀, 맞지 않으면 대기열, 자식은 대기열만, 여러 event를 차례로 시도, 선행 조건 끈 조상, 되돌린 걷기가 event를 남기지 않음, 유지되는 상태의 새 event와 대상 앞 상태의 옛 event(소스 안·밖), 새 instance가 옛 event를 보지 않음, TryFollowTransitions와 빠진 상태의 소비, event 없는 요청(완료 전환·문맥 요청) |
| `StateTreeEvents_Tick*` | OnlyOnEvents task, 앞 task가 보낸 event, 전역 task, `ForEachEvent` 소비 |
| `StateTreeEvents_Start*` | 사전 없음(`NotReady` — Error 뒤 Failed), Start·Stop이 비움, Start가 고른 상태의 event가 남음, 콜백 밖 보내기 |

### 9.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD61 | 활성 상태의 event는 instance 자리가 아니라 활성 상태 번호의 고정 칸에 둔다 | event는 노드 instance처럼 기본값을 복사해 만드는 값이 아니라 나눠 가진 값이다. 자리로 두면 자리 번호와 형식 표에 특별한 경우가 생긴다. 3.8절의 "SR3 필요 event 자리"를 없앤다 |
| SRD62 | 대기열은 보낸 순서를 늘 지킨다 | UE는 하나를 소비하면 마지막 event가 그 자리로 온다. 같은 입력에서 어느 event가 이기는지 설명하기 어렵다 |
| SRD63 | event는 보낸 뒤 바뀌지 않는다. property ref로도 쓸 수 없다 | UE 주석도 읽기 전용이라고 적는다(`:2821`). UE는 쓰기를 막지 못해 상태마다 사본을 만드는데(`:3611`), 사본이 안 만들어지는 길에서는 다른 상태가 바뀐 값을 본다 |
| SRD64 | event 소스 id는 상태·전환 id에서 계산한다 | UE와 같다. 에셋 칸을 더하면 복제·import 때 맞춰야 할 id가 하나 더 생긴다 |

### 9.11 SR3b — 전환 지연과 실행 난수

UE 5.8 원본: `StateTreeExecutionContext.cpp`의 `CleanState`(`:226`), `Start`(`:1513`), 남은 시간 줄이기(`:1887`), 만료 모으기(`:5805-5816`), 지연 판정(`:6010-6110`), `TryFollowTransitions`(`:8197`), `StateTreeTypes.h`의 `FStateTreeRandomTimeDuration`(`:537`), `StateTreeCompiler.cpp`(`:1643-1662`).

**값**

- 압축 전환의 지연은 `StateTreeRandomDuration`(UE `FStateTreeRandomTimeDuration`)이다. 시간과 편차를 0.01초 단위 uint16 두 개로 담는다. 둘 다 0이면 지연이 없는 것이다(`IsEmpty`). 그래서 0.005초보다 짧은 지연은 없는 것과 같다(UE와 같다).
- 뽑기는 [max(0, 시간 − 편차), 시간 + 편차]의 균등 정수를 100으로 나눈 값이다(`RandomStream::NextInt32InRange`). 편차가 0이어도 이 함수를 한 번 부른다. 거절 표본이 드물게(폭이 가장 넓을 때 약 0.003%) 출력을 더 쓰는 것 말고는, 편차 값을 고쳐도 뒤따르는 난수의 순서가 밀리지 않는다.
- 에셋의 `delayDuration`·`delayRandomVariance`는 초 단위 float 그대로다.

**컴파일**

| 규칙 | 진단 |
|---|---|
| 완료 계열이 아닌 trigger의 지연을 받는다(3.5절 `Unsupported`를 없앤다) | — |
| 지연을 켠 전환의 시간·편차가 유한하고 0–655.35초다. 완료 계열은 지연을 지우므로 보지 않는다 | Error `State Tree ({Asset}) {Where}: transition delay must be between 0 and 655.35 seconds`(SRD65) |
| 선택 방식이 TryFollowTransitions인 상태의 지연 전환 | 지금 있는 Warning 그대로(3.7절 5) |

**실행 상태**

지연 전환은 event 대기열처럼 `StateTreeInstanceData`가 가진다(`Array<StateTreeDelayedTransition>` — `StateTreeExecutionState`는 allocator 없이 초기화하는 값이다). 칸은 {상태 id, 전환 번호, 남은 시간, 붙잡은 event, 만료 마커}다. 전환 상태가 활성에서 빠질 때(Changed로 나갈 때) 그 상태 id의 칸을 지운다. Sustained로 남는 상태의 칸은 그대로다. Start와 Stop은 모두 비운다.

| 때 | 하는 일 |
|---|---|
| `TickUpdateTasks` 처음(전역 task 앞, UE `:1887`) | 모든 칸의 남은 시간에서 `max(0, deltaTime)`을 뺀다. `requestedStop`이 있으면 빼지 않는다. `TickTriggerTransitions`만 부르면 시간이 흐르지 않는다 |
| 판정 시작, 요청 소비 뒤 | 남은 시간이 0 이하인 칸에 만료 마커를 단다 |
| 처리기 모으기(4.11절) | 만료된 칸이 있는 상태도 상태 처리기를 넣는다(event가 없어도) |
| 판정 끝 | 만료 마커가 있는 칸을 모두 지운다. 쓰였는지는 보지 않는다 |

**전환 판정**(9.6절 앞에 더함). 꺼짐·우선순위·완료 계열 거르기를 지난 지연 전환은
1. 이 상태 id와 전환의 만료된 칸을 넣은 순서로 본다(UE는 만료를 모으며 `RemoveCurrentSwap`을 써 순서가 바뀐다 — SRD62와 같은 까닭으로 순서를 지킨다). condition을 다시 평가하지 않고 붙잡은 event로 요청한다(전환 event binding을 읽을 condition이 없다). 성공하면 `consumeEventOnSelect`일 때 그 event를 대기열에서 빼고(보통 이미 없다) 다음 전환으로 간다.
2. 만료된 칸이 없거나 요청이 모두 실패하면 보통 판정으로 이어 간다. trigger가 맞고 condition이 참이면
   - 만료되지 않은 칸 가운데 상태 id·전환·event가 모두 같은 것이 있으면 아무 일도 하지 않는다. 기다리는 동안에도 condition은 Tick마다 평가된다(UE와 같다).
   - 없으면 시간을 뽑는다. 0보다 크면 칸을 더하고 요청하지 않는다. 0이면 바로 요청한다.
   - OnEvent 전환은 event마다 따로 한다. 칸을 더한 event는 다음 event로 이어 가므로 event 수만큼 칸이 생긴다. 지연을 시작하는 것은 event를 소비하지 않는다. 다른 전환도 같은 event를 쓸 수 있다.
3. 더 높은 우선순위 요청 때문에 건너뛴 전환의 만료된 칸은 판정 끝에 사라진다. 요청이 상태를 떠나지 않았다면 다음 판정에서 지연이 새로 시작된다(UE와 같다).

- 칸은 `IsEmpty()`가 아닌 전환만 만든다. TryFollowTransitions는 지연 전환을 따라가지 않는다(UE `:8197`).
- 칸 할당이 실패하면 Error `State Tree ({Asset}) delayed transition from '{State}' can't be stored: {Code}` 뒤 그 칸만 버린다. 바로 전환하지 않는다. OnTick 전환은 다음 판정에서 다시 시작하고 tree는 계속한다(SRD26과 같은 규칙).
- 기다리는 칸을 볼 수 있게 `StateTreeInstanceData::DelayedTransitions()`를 읽기로 준다(UE 시험이 `GetExecutionState()->DelayedTransitions`를 본다). SR3d의 일정 tick이 남은 시간을 읽는다(UE `:554`).

**실행 난수**

- `StateTreeStartParameters::randomSeed`(`Optional<uint64>`)로 받아 `StateTreeExecutionState::random`(`RandomStream`)을 Start마다 새로 시작한다. 같은 seed·같은 입력이면 같은 결과다.
- 주지 않으면 고정 상수 `StateTreeDefaultRandomSeed`다. UE는 시각(`FPlatformTime::Cycles()`)을 쓴다(SRD66). 여러 instance가 서로 다르게 움직이려면 부르는 쪽이 seed를 준다. SR6의 `StateTreeComponent`가 액터의 안정 id에서 만들어 준다.
- 쓰는 곳은 지연, SR4a의 무작위 선택(10.4절), SR5a의 Random condition과 노드의 `StateTreeExecutionContext::Random()`(11.3절)이다.

**시험**

| 시험 | 내용 |
|---|---|
| `StateTreeRandomDuration_*` | 반올림·상한, `IsEmpty` 경계(0.004·0.005초), 뽑은 값의 범위와 양 끝, 편차 > 시간이면 아래 끝이 0, 편차 0도 난수 한 번 |
| `StateTreeCompile_TransitionDelay` | 범위 밖·NaN·무한 Error, 양 끝값 허용, 완료 계열은 지우고 Error 없음, TryFollow Warning |
| `StateTreeDelay_Tick*` | UE `Transition.Delay`·`DelayZero` 옮김, 남은 시간 줄이기 순서, 음수 deltaTime, `TickTriggerTransitions`만 부르면 그대로, 기다리는 동안 condition이 거짓이 되어도 전환, 기다리는 전환이 겹쳐 생기지 않음, 만료 뒤 요청 실패면 다시 시작 |
| `StateTreeDelay_Lifetime*` | 상태를 떠나면 지움, 자식만 바뀌면 유지, 부모 상태의 지연, Stop·Start가 비움, 같은 상태로 다시 들어가면 새로 |
| `StateTreeDelay_Priority*` | 같은 판정의 더 높은 우선순위가 이기면 만료 칸이 사라짐, 두 지연 전환이 같이 만료 |
| `StateTreeDelay_Event*` | 붙잡은 event가 대기열이 빈 뒤에도 대상 상태의 필요 event로 쓰임, event마다 칸, 소비하지 않음, event 없이도 처리기가 돎 |
| `StateTreeDelay_Random*` | 같은 seed 같은 순서, 다른 seed, 기본 seed, Start마다 다시 시작 |
| `StateTreeDelay_AllocationFailure` | 칸 할당 실패의 Error, tree 유지, 다음 Tick에 다시 시작 |

**결정**

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD65 | 지연이 담을 수 있는 범위 밖이면 컴파일 Error다 | UE는 uint16 범위로 말없이 자른다. 편집기 상한이 25초라 드러나지 않지만, 도구나 import가 쓴 큰 값은 다른 시간으로 돌게 된다 |
| SRD66 | 난수 seed는 부르는 쪽이 주고, 없으면 고정 상수다. SRD35가 적은 "소유자 id 섞기"는 소유자를 아는 SR6 컴포넌트가 한다 | 이 모듈은 World와 소유자를 모른다. instance data의 주소나 생성 순번을 섞으면 실행마다 결과가 달라진다 |
| SRD67 | 만료된 칸은 따로 옮기지 않고 마커를 달아 판정 끝에 지운다 | UE는 만료 배열을 새로 만든다. 판정 중 칸이 지워질 일이 없으므로 마커로 충분하고 할당 실패 길이 하나 준다 |

### 9.12 SR3c — delegate

task가 "일이 일어났다"고 알리고(dispatcher), 다른 task의 콜백이나 상태의 전환이 듣는다(listener). event와 달리 누가 누구를 듣는지 에셋 binding이 정한다. 그래서 태그 판정도 대기열도 없다. 매 Tick 확인하는 대신 콜백을 기다리는 task에 쓴다.

UE 5.8 원본: `ST/Public/StateTreeDelegate.h`, `StateTreeExecutionContext.cpp`의 `GetTriggerTransitionEvent`(`:170`), `CleanState`(`:226`), `MarkDelegateAsBroadcasted`(`:299`), 반복 조건(`:2028`), `BroadcastDelegate`·`BindDelegate`·`UnbindDelegate`(`:2043-2166`), 판정 중 목록(`:5760-5772`), `StateTreeExecutionTypes.cpp`의 `FStateTreeDelegateActiveListeners`(`:290-406`), `StateTreePropertyBindingCompiler.cpp`의 `CompileDelegateDispatchers`·`CompileTaskCompletionDelegateDispatchers`·`CompileDelegateListeners`(`:148-363`), `StateTreeCompiler.cpp`의 OnDelegate 전환(`:1614-1637`), 시험 `StateTreeDelegateTest.cpp`.

**선언과 사용**

```cpp
// 알리는 task의 instance
ROCKS_PROPERTY(Edit) StateTreeDelegateDispatcher onArrived;
// 듣는 task의 instance
ROCKS_PROPERTY(Edit) StateTreeDelegateListener arrived;

// 알리는 task의 Tick 안
context.BroadcastDelegate(instance->onArrived);

// 듣는 task의 EnterState 안. 상태를 나가면 저절로 풀린다.
auto bound = context.BindDelegate(
    instance->arrived,
    Delegate<void(StateTreeExecutionContext&)>::CreateLambda(
        [this](StateTreeExecutionContext& context) noexcept {
            context.FinishTask(*this, StateTreeFinishTaskType::Succeeded);
        }));
```

- `StateTreeDelegateDispatcher`(UE `FStateTreeDelegateDispatcher`)와 `StateTreeDelegateListener`(UE `FStateTreeDelegateListener`)는 저장하는 멤버가 없는 `final` 리플렉션 struct다. 형식 id가 정확히 같은 멤버만 알아본다. dispatcher는 template 안의 번호를, listener는 듣는 dispatcher 번호와 자기 번호를 가진다. 모두 `ROCKS_NATIVE`이고 컴파일이 instance 기본값에 쓴다(8.7절 property ref와 같은 방식).
- 번호는 그 template 안에서만 뜻이 있다(SRD68). 묶이지 않은 dispatcher를 알리는 것과 묶이지 않은 listener를 묶는 것은 아무 일도 하지 않는다(UE와 같다).

**에셋**

| 칸 | 뜻 |
|---|---|
| `StateTreeTransition::delegateListener`(`StateTreeDelegateListener`) | OnDelegate 전환이 듣는 자리. 대상 경로가 {전환 id, `delegateListener`}인 binding으로 묶는다. 값은 쓰지 않는다 |
| `StateTreePropertyBinding::completion`(`StateTreeTaskCompletionCondition` — None·Succeeds·Fails·Completes, 기본 None) | None이 아니면 소스는 멤버가 아니라 "소스 task가 끝남"이다. 소스 경로에 세그먼트가 없다(UE `AddTaskCompletionBinding`) |

**컴파일**

처음에 모든 노드 기본값의 dispatcher·listener 번호를 비운다. 안쪽 struct와 배열 원소의 것도 비운다. 에셋 기본값에 실행 중 값을 대입했으면 옛 번호가 들어 있고, 그 번호가 다른 자리의 새 번호와 겹치면 남의 콜백을 부르기 때문이다. `InstancedStruct`·Map·Set·Optional에 든 것은 비우지 않는다. 그 뒤 대상이 listener인 binding은 복사가 아니라 연결로 처리한다.

| 규칙 | 진단(Error) |
|---|---|
| listener의 소스는 dispatcher 멤버이거나 `completion` binding이다 | `State Tree ({Asset}) {Owner}: delegate listener {Target} cannot listen to {Source}, it is not a delegate dispatcher` |
| dispatcher는 evaluator·전역 task·상태 task의 instance에 있다. 매개변수·문맥 data·event의 것은 받지 않는다(UE CVar `EnableParameterDelegateDispatcherBinding`은 기본 거짓이다) | 같은 문구 |
| listener는 evaluator·전역 task·상태 task의 instance나 전환에 있다. condition의 instance는 평가가 끝나면 사라지고, 매개변수에는 콜백을 묶을 노드가 없다 | `... delegate listener {Target} must be on a task or an evaluator` |
| `completion`이 있는 binding은 소스가 task이고 소스 경로가 비고 대상이 listener다 | `... task completion binding needs a task with an empty source path and a delegate listener` |
| 노드의 listener는 앞서 갱신되는 노드만 듣는다(7.5절 접근 규칙 그대로) | 7.5절 "not updated before" |
| dispatcher·listener와 그것을 담은 struct(배열 원소 포함)는 다른 값으로 복사하거나 다른 값에서 복사할 수 없고 property ref로 가리킬 수도 없다. UE는 경로 끝의 멤버만 본다. `InstancedStruct`에 담긴 것은 보지 않는다 | `... delegate {Path} can only be bound between a dispatcher and a listener` |
| listener에 BindOutput·BindContext를 둘 수 없다. BindInput은 된다(묶지 않으면 7.6절의 필수 Error) | `... delegate listener {Path} can only have the input binding usage` |
| OnDelegate 전환에 listener binding이 있다(꺼진 전환도 본다 — UE와 같다) | `State Tree ({Asset}) {Where}: On Delegate transition requires to be bound to some delegate dispatcher` |
| OnDelegate를 다른 trigger와 섞지 않는다(9.3절 OnEvent와 같은 이유) | `Unsupported` `trigger OnDelegate combined with another trigger` |
| 전환에서는 `delegateListener`만 이을 수 있다 | `State Tree ({Asset}) {Where}: only the delegate listener of a transition can be bound` |
| 이을 자리가 기본값에 있다(배열 원소) | `... delegate {Path} is not in the default value` |
| dispatcher·listener가 각각 65,535개 이하다 | `State Tree ({Asset}) has too many bound delegates` |

- 전환의 listener는 접근 규칙을 보지 않는다. 부모 상태의 전환이 자식 상태의 task를 들을 수 있다(UE 시험 `BroadcastingInTransitionsTick`). 소스가 지금 활성인지는 실행 중에 저절로 정해진다.
- 같은 자리의 dispatcher는 번호 하나를 나눈다. (task, completion 종류)도 번호 하나다. 번호는 대상 노드 순, 그 뒤 전환 순으로 매겨 같은 에셋이면 늘 같다.
- trigger가 OnDelegate가 아닌 전환의 listener binding은 쓰지 않는다(소스가 있는지도 보지 않는다 — 9.3절 `requiredEvent`와 같다).
- template에 더하는 것: 압축 전환의 `requiredDelegate`, 상태 마커 `hasDelegateTriggerTransitions`(켜진 전환만), `CompletionDispatchers()` 표({노드, 종류, dispatcher 번호}), 실행 task의 마커 `hasCompletionDispatcher`, 켜진 OnDelegate 전환 수(알림 목록의 상한).

**듣기**

| 함수 | 뜻 |
|---|---|
| `BindDelegate(listener, Delegate<void(StateTreeExecutionContext&)>) → Result<void>` | 지금 콜백 중인 노드로 콜백을 묶는다. 같은 listener가 이미 있으면 바꾼다. 콜백 밖이면 `NotReady`, 할당 실패면 `OutOfMemory`이고 앞의 콜백은 그대로다 |
| `UnbindDelegate(listener)` | 푼다(없으면 아무 일도 없다) |

- 묶은 콜백은 노드가 속한 상태의 id와 노드 번호를 기억한다. 그 상태가 활성에서 빠질 때 지운다(지연 칸과 같은 때 — 9.11절). 전역 노드의 것은 frame이 없어질 때 지운다. 같은 상태로 다시 들어가는 Sustained 전환은 상태 id가 그대로라 묶은 것도 남는다.
- 콜백은 문맥을 받는다(SRD69). 부르는 동안 "지금 노드"는 묶은 노드이고 "지금 상태"는 그 상태다. 그래서 콜백 안에서 `InstanceDataAs`, `FinishTask`, `RequestTransition`, property ref를 그 노드의 것으로 쓸 수 있다. 부른 뒤에는 앞의 마커로 되돌린다. 갱신 밖에서 알리면(9.13절) 문맥 data와 외부 data가 없으므로 `IsExternalDataReady()`를 먼저 묻는다.
- 목록의 항목은 하나씩 따로 할당한다. 콜백 안에서 새로 묶어 배열이 늘어도 실행 중인 콜백의 주소가 바뀌지 않는다. 알리는 동안 푼 항목은 마커만 달고, 가장 바깥 알리기가 끝난 뒤 지운다.

**알리기**: `BroadcastDelegate(dispatcher)`는 노드 콜백 안에서 부른다. 밖이면 Error `State Tree ({Asset}) BroadcastDelegate was called outside a node callback` 뒤 무시한다.
1. 부르기 시작할 때 있던 항목을 묶은 순서로 본다. dispatcher가 같고, 노드가 들어가기를 받았고(번호 ≤ `activeNodeIndex`), 상태가 활성인 것만 부른다. 그래서 먼저 나간 task는 뒤에 나가는 task의 알림을 받지 않는다(UE 시험 `ListeningToDelegateOnExit`).
2. 활성 상태 가운데 이 dispatcher를 듣는 켜진 전환이 있으면 dispatcher 번호를 "알려짐" 목록에 한 번 넣는다. 목록은 frame을 만들 때 최대 수만큼 잡아 두므로 넣기는 실패하지 않는다.

**task 완료 알리기**: task의 완료 칸이 바뀌고 그 값이 Running이 아니면, 출력 복사 뒤에 표에서 그 노드의 dispatcher를 표 순서로 알린다. Succeeds는 Succeeded, Fails는 Failed와 Stopped, Completes는 셋 다에 맞는다. 때는 넷이다: 전역 task 시작, 상태 task `EnterState`, `Tick`, `FinishTask`. 전역 task가 시작에서 끝나면 활성 상태가 아직 없으므로 콜백만 듣고 전환은 듣지 못한다(UE와 같다). 먼저 `FinishTask`로 끝낸 task가 뒤이어 같은 결과를 돌려주면 칸이 바뀌지 않으므로 다시 알리지 않는다. 마지막 활성 상태를 통째로 끝내는 길(4.10절 "켜진 task 없음")은 task가 끝난 것이 아니라 알리지 않는다.

**전환 판정**(9.6절에 더함)
- 판정을 시작할 때 "알려짐" 목록을 판정용 목록으로 옮기고 빈 목록으로 시작한다. 판정이 끝나면 판정용 목록을 비운다. 판정 중 task `TriggerTransitions`가 알린 것은 다음 판정이 본다.
- 상태 처리기는 판정용 목록이 비지 않았고 `hasDelegateTriggerTransitions`일 때도 넣는다.
- OnDelegate 전환은 `requiredDelegate`가 판정용 목록에 있으면 event 없이 condition을 평가한다. 지연(9.11절)도 그대로 걸린다. TryFollowTransitions도 같은 목록으로 따라간다. Start의 첫 선택에서는 목록이 비어 있다.
- 4.7절 3의 반복은 `lastTickStatus`가 Running이어도 "알려짐" 목록이 비지 않았으면 한 번 더 판정한다(UE `:2028`). 들어가기·나가기에서 알린 것이 같은 Tick에 처리된다. 최대 5번은 그대로다.
- `EnterState`에서 알린 것은 Start 뒤에도 남아 첫 Tick의 판정이 본다. 새 Start와 Stop은 두 목록과 묶은 콜백을 모두 비운다.

**시험**

| 시험 | 내용 |
|---|---|
| `StateTreeCompile_Delegate*` | 위 표의 규칙마다 양성·음성, 번호 나누기와 결정성, 완료 표, 옛 번호 비우기, 꺼진 전환·다른 trigger, 배열 원소의 dispatcher |
| `StateTreeDelegate_Listen*` | UE `ConcurrentListeners`·`MutuallyExclusiveListeners`·`Rebroadcasting`·`SelfRemoval`·`WithoutRemoval`·`GlobalDispatcherAndListener`·`ListeningToDelegateOnExit`·`ManyListeners` 옮김. 콜백 안에서 새로 묶기·다시 묶기, 묶이지 않은 양쪽, 콜백 밖 호출 |
| `StateTreeDelegate_Callback*` | 콜백 안의 지금 노드·상태와 되돌리기, `FinishTask`·`RequestTransition`·`Stop` |
| `StateTreeDelegate_Transition*` | UE `Transitions`·`BroadcastingInTransitionsTick`, 판정 중 알림은 다음 판정, 한 판정 뒤 사라짐, 지연, TryFollow, `EnterState`의 알림이 첫 Tick까지 남음, 부모 전환이 자식 task를 들음 |
| `StateTreeDelegate_Completion*` | UE `TaskCompletionDispatcher` 시험 옮김(종류 셋), 네 때 모두, 한 번만 알림, 출력 복사 뒤, 켜진 task 없음은 알리지 않음 |
| `StateTreeDelegate_AllocationFailure` | 묶기 실패의 오류와 앞 콜백 유지, frame 만들기 실패 |

**결정**

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD68 | dispatcher는 GUID가 아니라 template 안의 번호로 가린다 | UE는 컴파일마다 GUID를 만들고 앞 컴파일 결과를 에셋에 저장해 같은 값을 다시 준다. Rocks는 컴파일이 결정적이고 다시 컴파일한 template은 처음부터 다시 시작하므로 저장할 것이 없다. template 사이에서 나누지 않는 것은 UE도 같다 |
| SRD69 | 콜백은 실행 문맥을 인자로 받는다 | UE 콜백은 인자가 없어 묶을 때 약한 문맥을 잡아 둔다. Rocks의 문맥은 호출마다 만드는 값이라 잡아 두면 안 된다. 알리는 쪽이 늘 문맥을 가지므로 넘기는 것이 안전하고 할당도 없다. 콜백 밖에서 쓸 약한 문맥은 SR3d다 |
| SRD70 | 묶을 수 없는 자리(condition·매개변수)의 listener는 컴파일 Error다 | UE는 condition의 listener를 받지만, 평가마다 묶이고 instance는 바로 사라져 무엇을 부르는지 알 수 없다 |

### 9.13 SR3d — 약한 실행 문맥과 일정 tick

노드 콜백 밖(물리 콜백, 비동기 일의 끝, UI)에서 tree에 말을 걸려면 "그 노드가 아직 돌고 있는가"를 알아야 한다. 약한 실행 문맥이 그 일을 한다. 일정 tick은 tree가 다음에 언제 돌아야 하는지를 알려, 할 일이 없는 tree를 재운다. 자는 tree를 밖의 일이 깨우므로 둘을 함께 만든다.

UE 5.8 원본: `ST/Public/StateTreeAsyncExecutionContext.h`·`.cpp`, `StateTreeExecutionTypes.h`의 `FStateTreeScheduledTick`·`ETickReason`, `StateTreeExecutionContext.cpp`의 `GetNextScheduledTick`(`:409-570`), 일정 요청(`:874-915`), `ScheduleNextTick`(`:945`), `StateTreeExecutionExtension.h`, `StateTreeCompiler.cpp`의 `CustomTickRate`(`:883-889`), 시험 `StateTreeWeakContextTest.cpp`·`StateTreeTestAsyncExecution.cpp`·`StateTreeTest.cpp`의 일정 tick 시험.

**약한 실행 문맥**

```cpp
// 노드 콜백 안에서 만들어 간직한다. 복사할 수 있다.
StateTreeWeakExecutionContext weak = context.MakeWeakExecutionContext();
request.onFinished = [weak]() noexcept {
    static_cast<void>(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
};

// 여러 일을 한꺼번에 할 때다. 노드가 이미 나갔으면 부르지 않고 거짓이다.
weak.Run([&](StateTreeExecutionContext& now) noexcept {
    now.InstanceDataAs<LoadInstance>(*now.CurrentNode())->path = Move(path);
    now.BroadcastDelegate(now.InstanceDataAs<LoadInstance>(*now.CurrentNode())->onLoaded);
});
```

| 함수 | 뜻 |
|---|---|
| `StateTreeExecutionContext::MakeWeakExecutionContext()` | 지금 콜백 중인 노드·상태와 이 실행을 기억한 값이다. 할당하지 않는다. 콜백 밖에서 만들면 노드 없이 instance data만 가리킨다 |
| `IsValid()` | instance data가 살아 있고, 노드에서 만들었으면 같은 실행의 그 상태가 활성이며 노드가 들어가기를 받고 나가지 않았다 |
| `Run(call) → bool` | 유효하면 기억한 노드·상태를 "지금 노드·지금 상태"로 둔 실행 문맥을 만들어 `call(context)`를 부른다. 유효하지 않으면 부르지 않고 거짓이다. 문맥은 `call`이 끝날 때까지만 쓴다 |
| `SendEvent`·`RequestTransition`·`FinishTask(type)`·`BroadcastDelegate`·`BindDelegate`·`UnbindDelegate`·`UpdateScheduledTickRequest` | 한 가지만 할 때의 줄임이다. `Run`으로 같은 이름의 문맥 함수를 부른다. 유효하지 않으면 거짓이다. `BindDelegate`만 `Result<void>`이고 유효하지 않으면 `NotReady`다 |

- UE의 강한 문맥(`TStateTreeStrongExecutionContext`)은 owner·에셋·저장소를 붙잡고 일부 기능만 다시 구현한다. Rocks는 `Run`이 빌려주는 보통 실행 문맥으로 대신한다(SRD71). 그래서 property ref 읽기·쓰기(8.8절)와 `InstanceDataAs`도 콜백 안과 똑같이 된다.
- instance data는 `Initialize`에서 작은 연결점(`StateTreeInstanceAnchor`)을 하나 만들어 쥔다. 약한 문맥은 그것을 `WeakPtr`로 본다. instance data의 `Reset`·소멸 뒤에는 모두 무효다. 약한 문맥은 instance data의 allocator보다 오래 살면 안 된다.
- frame을 만들 때마다 새 실행 번호를 준다. 새로 `Start`하면 앞 실행의 노드에서 만든 문맥은 무효다. 실행 번호는 `Stop`이 되돌리지 않는다.
- 유지 전환(Sustained)으로 나갔다 다시 들어온 노드는 같은 상태의 같은 실행이다. 앞에서 만든 문맥도 다시 유효하다(UE와 같다). 앞의 비동기 일과 구별하려면 `ExitState`에서 그 일을 취소한다.
- condition 콜백에서 만든 문맥은 instance가 평가 뒤 사라지므로 상태만 본다: `InstanceDataOf`는 nullptr이고(`InstanceDataAs`는 instance가 없는 노드와 같이 Fatal이다), 활성이 아닌(고르는 중이었던) 상태에서 만든 것은 그 상태가 들어가기를 받은 뒤에야 유효하다.
- 태그 사전과 객체 접근(11.11절) 포인터를 이어받는다. 문맥 data와 외부 data는 이어받지 않는다(그 호출 동안만 유효한 값이다). `Run` 안의 문맥 data 읽기는 빈 값이고, 문맥 data를 소스로 하는 복사는 건너뛴다. 외부 data는 수집하지 않으므로 읽으면 Fatal이다(6.5절 규칙 그대로). `Run` 안에서 알리면 듣는 콜백도 이 문맥을 받으므로, 외부 data를 읽는 콜백은 `IsExternalDataReady()`를 먼저 묻는다.
- 갱신 중(다른 노드 콜백 안)에 `Run`을 불러도 된다. 그때는 콜백 안에서 부른 것과 같다. 다른 것은 둘이다. `Stop`은 문맥 data를 보지 않고 바로 미룬다. `TriggerTransitions` 안의 전환 요청은 그 판정에 끼지 않고 대기열에 들어가 다음 판정이 본다(UE와 같다).
- `Run` 안에서 instance data를 `Reset`하거나 없애지 않는다.
- 갱신 밖의 `Run` 동안 단계는 `External`이다. 이 실행에 host가 있으면 위의 host도 모두 그렇다(11.16절). 그 안에서 `Start`·`Tick`은 "갱신 중" Error로 거부한다. `Stop`은 미룬다. 멈추려면 문맥 data가 있는 온전한 문맥이 필요하고, 알리는 중인 콜백 목록을 지울 수 없기 때문이다. 미룬 `Stop`은 다음 `Tick`이 task를 갱신하지 않고 바로 처리한다(SRD72). 그 앞에 `Stop`·`Start`를 직접 불러도 된다. `Run` 안에서 온전한 문맥을 따로 만들어 부른 `Stop`도 똑같이 미루고 깨운다.
- 갱신 밖의 복사가 할당에 실패하면 실행을 `Failed`로 끝내기로 적고 깨운다. 다음 `Tick`이 끝낸다.
- 스레드: instance data를 가진 쪽 스레드 전용이다. 다른 스레드의 끝남은 그 스레드에서 약한 문맥을 부르지 않고, 가진 쪽 스레드로 넘긴 뒤 부른다.

**다시 복사**: `CopyInputBindings()`·`CopyOutputBindings()`(UE 같은 이름)를 실행 문맥에 더한다. 지금 노드의 묶음을 다시 복사한다. 콜백 안과 `Run` 안에서 쓴다. 비동기로 채운 출력을 바로 내보낼 때 쓴다. 모든 복사를 했으면 참이다.

**일정 tick 값**: `StateTreeScheduledTick`은 네 가지 가운데 하나와 까닭(`StateTreeTickReason`)이다.

| 만들기 | 뜻 |
|---|---|
| `Sleeping()` | 밖의 일이 깨울 때까지 돌지 않는다 |
| `EveryFrame(reason)` | frame마다 돈다 |
| `NextFrame(reason)` | 다음 frame에 한 번 돌고 다시 묻는다 |
| `After(seconds, reason)` | 그 시간 뒤에 돈다. 0은 `NextFrame`이다. 음수나 유한하지 않은 값은 Error 로그 뒤 `NextFrame`이다. UE는 0을 frame마다로 본다 |

**다음 tick 묻기**: `StateTreeExecutionContext::NextScheduledTick()`은 가진 쪽이 `Start`와 `Tick` 뒤에 부른다. 위에서부터 처음 맞는 것이다.

| 순서 | 조건 | 답 |
|---|---|---|
| 1 | 돌고 있지 않다 | `Sleeping` |
| 2 | 미룬 `Stop`이 있다 | `NextFrame(StopRequest)` |
| 3 | 스키마가 일정 tick을 허락하지 않는다 | `EveryFrame(Forced)` |
| 4 | 활성 상태의 정한 간격(`customTickRate`) 가운데 가장 작은 것이 0이다 | `EveryFrame(StateCustomTickRate)` |
| 5 | 정한 간격이 하나도 없고, 전역 task나 활성 상태의 task가 Tick을 바란다(`cachedRequestTick`, event가 있으면 OnlyOnEvents도) | `EveryFrame(TaskTicking)` |
| 6 | 정한 간격이 하나도 없고, 활성 상태에 볼 전환이 있다(OnTick, event가 있을 때 OnEvent, 알림이 있을 때 OnDelegate) | `EveryFrame(TransitionTicking)` |
| 7 | 노드의 일정 요청이 `EveryFrame`이나 `NextFrame`이다 | 그 요청 |
| 8 | 기다리는 전환 요청이 있다 | `NextFrame(TransitionRequest)` |
| 9 | 대기열에 event가 있거나(Tick이 비워야 한다) 판정을 기다리는 알림이 있다 | `NextFrame(Event)`, `NextFrame(Delegate)` |
| 10 | 전역 task나 활성 상태의 완료가 처리되지 않았거나, 정한 간격이 없고 활성 상태에 켜진 task가 하나도 없다(Tick이 그 상태를 끝낸다 — 4.10절) | `NextFrame(CompletedState)` |
| 11 | 정한 간격, 노드의 시간 요청, 지연 전환의 남은 시간 가운데 가장 짧은 것 | `After(...)` |
| 12 | 그 밖 | `Sleeping` |

- 정한 간격이 하나라도 있으면 다른 상태의 Tick 바람보다 앞선다(UE와 같다). 느리게 돌아도 되는 상태를 디자이너가 정하는 칸이기 때문이다.
- 가진 쪽은 `Tick`에 실제로 지난 시간을 넘긴다. 자는 동안의 시간도 합쳐 지연 전환과 task가 본다.
- UE와 다른 곳: 전역 task의 까닭이 None이 아니라 `TaskTicking`이다(UE는 채우지 않는다). 2는 SRD72 때문에 더했다. 9의 알림과 10의 "켜진 task 없음"도 더했다. UE는 정한 간격이 있으면 알림을 그 간격만큼 늦게 보고, task가 없는 상태에서는 끝내 줄 Tick을 부르지 않아 거기서 잠든다.
- 10은 완료 칸을 직접 본다. 들어가기·나가기 콜백이 다른 노드를 끝내면 그 갱신의 결과에는 남지 않기 때문이다.
- evaluator는 tick 때를 정하지 않는다(UE와 같다). 자는 동안에도 값을 새로 내야 하는 evaluator가 있는 tree는 일정 요청이나 상태의 간격을 쓴다.

**노드의 일정 요청**: `AddScheduledTickRequest(tick) → Result<StateTreeScheduledTickHandle>`, `UpdateScheduledTickRequest(handle, tick) → bool`, `RemoveScheduledTickRequest(handle) → bool`. 여러 요청은 `EveryFrame`, `NextFrame`, 가장 짧은 시간 순으로 하나를 고른다. 까닭이 None이면 `ScheduledTickRequest`로 채운다. 요청은 노드가 지운다(UE와 같다 — 상태를 나가도 남으므로 `ExitState`에서 지운다). `Start`·`Stop`은 모두 비운다.

**깨우기**: `StateTreeTickScheduler`(UE `FStateTreeExecutionExtension::ScheduleNextTick`)는 가진 쪽이 구현하는 interface다. `StateTreeInstanceData::SetTickScheduler`로 둔다. instance data보다 오래 살아야 한다. 갱신 밖에서 다음 일이 생기면 `ScheduleNextTick(reason)`을 부른다: event 보내기, 전환 요청, 활성 전환이 듣는 알림, 상태를 끝낸 `FinishTask`, 일정 요청 바꾸기, 미룬 `Stop`, 복사 실패. 갱신 중에는 부르지 않는다. 가진 쪽이 갱신 뒤에 `NextScheduledTick()`을 묻기 때문이다. 스키마가 일정 tick을 허락하지 않으면 늘 frame마다 돌므로 부르지 않는다. 이 안에서 tree를 돌리지 않는다. 다음 tick만 예약한다.

**에셋과 컴파일**

| 칸 | 뜻 |
|---|---|
| `StateTreeSchema::IsScheduledTickAllowed()` | 기본 거짓(UE와 같다). template이 값을 간직한다 |
| `StateTreeState::hasCustomTickRate`·`customTickRate`(초) | 압축 상태로 옮긴다. 음수나 유한하지 않은 값은 Error다(`State Tree ({Asset}) state ({State}): custom tick rate {Value} has to be finite and not negative`). UE는 음수를 0으로 바꾸고 Warning만 낸다(SRD73). 스키마가 허락하지 않으면 Warning 뒤 쓰지 않는다(`... custom tick rate is not used because the schema does not allow scheduled ticks`). UE는 조용히 버린다 |

**시험**

| 시험 | 내용 |
|---|---|
| `StateTreeWeak_Valid*` | UE `WeakContext` 시험 옮김: 상태 task·전역 task·condition·콜백 밖에서 만든 것, 나간 뒤, 같은 상태로 다시 들어간 뒤, 새 `Start`, `Reset`, data 소멸 뒤, 복사한 값 |
| `StateTreeWeak_Run*` | 지금 노드·상태, property ref, 문맥 data 없음, 갱신 중 `Run`, `Start`·`Tick` 거부, 미룬 `Stop`(다음 Tick이 task를 갱신하지 않음, 직접 `Stop`·`Start`), 알리는 콜백 안의 `Stop`, `TriggerTransitions` 안의 전환 요청 |
| `StateTreeWeak_Actions*` | 줄임 함수마다 유효·무효, `FinishTask`가 다음 Tick에 전환을 냄, 전환 요청의 원본 상태 |
| `StateTreeWeak_CopyBindings` | 입력·출력 다시 복사, 묶음 없음, 없는 소스(`StateTreeWeak_CopyMissingSource`) |
| `StateTreeSchedule_Next*` | 위 표의 줄마다 하나 이상과 앞뒤 줄의 우선순위, 간격 여럿의 최소, 지연과 요청의 최소, 시작·들어가기·나가기 콜백이 끝낸 다른 task와 전역 task |
| `StateTreeSchedule_Request*` | 고르는 순서, 바꾸기·지우기, 없는 handle, `Start`·`Stop`이 비움, 할당 실패 |
| `StateTreeSchedule_Wake*` | 까닭마다 한 번(온전한 문맥의 `Stop`, 복사 실패 포함), 갱신 중에는 없음, 듣는 전환이 없는 알림, 허락하지 않는 스키마 |
| `StateTreeCompile_CustomTickRate` | 옮긴 값, 음수·NaN·무한대, 허락하지 않는 스키마 |

**나눔**: SR3d1 약한 실행 문맥·다시 복사, SR3d2 일정 tick·깨우기.

**결정**

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD71 | 강한 문맥 형식을 두지 않고 `Run`이 보통 실행 문맥을 빌려준다 | UE의 강한 문맥은 GC와 다른 스레드에서 소멸하는 저장소를 붙잡으려는 것이다. Rocks의 instance data는 한 스레드의 값이라 호출 동안 사라지지 않는다. 같은 기능을 두 번 구현하지 않으므로 콜백 안팎의 규칙이 갈리지 않는다 |
| SRD72 | 갱신 밖 `Run` 안의 `Stop`은 다음 `Tick`이 처리한다 | 약한 문맥에는 나가기 콜백이 쓸 문맥 data가 없다. 콜백 안의 `Stop`이 미뤄지는 것과도 같다 |
| SRD73 | 잘못된 간격은 컴파일 Error다 | 지연 값(SRD65)과 같다. 조용히 바꾸면 에셋의 값과 도는 값이 달라진다 |
