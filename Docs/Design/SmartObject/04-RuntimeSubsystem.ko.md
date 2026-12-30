# Smart Object — 4. 실행 상태와 subsystem

[목차](README.ko.md)

## 4. SMO3·SMO4 — 실행 상태

UE 5.8 원본: `SOM/Private/SmartObjectSubsystem.cpp`·`SmartObjectRuntime.cpp`·`SmartObjectComponent.cpp`, `SOM/Public/SmartObjectRequestTypes.h`.

### 4.1 handle

| 형식 | 내용 |
|---|---|
| `SmartObjectHandle` | 번호 + 세대. 0은 빈 값 |
| `SmartObjectSlotHandle` | 객체 handle + 자리 번호(uint16) |
| `SmartObjectUserHandle` | 예약마다 새로 주는 번호(uint32). 0은 빈 값이고, 한 바퀴 돌면 0을 건너뛴다 |
| `SmartObjectClaimHandle` | 자리 handle + 사용자 번호. 예약 token이다 |

넷 다 `ROCKS_STRUCT(ScriptType)` 값이다. blackboard의 Struct key, StateTree 문맥 data, Sparks가 그대로 쓴다. 저장하지 않는 값이다. 필드가 모두 Transient라 저장 데이터에 들어가도 로드하면 빈 값이다. 번호와 세대는 실행마다 처음부터 다시 세므로, 저장하면 다른 객체를 가리킬 수 있기 때문이다.

### 4.2 `SmartObjectSubsystem`

World subsystem이다. 게임 스레드 전용이다. 게임 World와 편집 World에 만든다. 편집 World에서는 시험할 때만 돈다(8.5절). UE는 네트워크 클라이언트 World에도 만들지 않는다. Rocks의 World는 아직 자기 네트워크 모드를 모르므로, 네트워킹이 그것을 World에 알릴 때 맞춘다.

| 때 | 동작 |
|---|---|
| 시작 전(게임 시작 단계 앞) | `Register(component)`는 목록에 모으고 성공이다. `Create`·예약은 `NotReady`, 찾기는 빈 결과다 |
| 시작 | 모은 컴포넌트를 등록 순서로 등록한다. BeginPlay 전이다 |
| CVar `smart_object.enabled`(기본 1)가 0인 채 시작 | 끝날 때까지 시작 전과 같다. 등록은 모으지 않고 `NotReady`다. 시작 전에 모은 것은 그대로 두고 등록하지 않는다 |
| World가 끝남 | 새 등록·만들기·예약을 `ShuttingDown`으로 거부한다. World는 Actor를 먼저 없애므로 컴포넌트의 객체는 그때 없어지고, 남은 객체(모음 객체 포함)를 `OnWorldEndPlay`에서 등록의 거꾸로 순서로 없앤다(4.3절) |
| 시작에 실패함 | World는 `OnWorldEndPlay`를 부르고 다시 시작할 수 있다. 객체를 모두 없애고, 아직 있는 컴포넌트를 등록 순서로 다시 모은다 |

객체마다 가지는 상태: 등록 번호(늘기만 하는 uint64 — 결과 순서 SMOD7), template, 월드 transform, 주인 컴포넌트(약한 handle), 주인 값(`InstancedStruct<>`), 객체 태그, 끈 까닭 16bit, 객체 조건 상태, 자리 목록, 공간 색인 자리, event(`SharedPtr<MulticastDelegate>` — 4.8절).

자리마다 가지는 상태: 상태(`Free`·`Claimed`·`Occupied`), 켜짐, 태그, 사용자 번호, 예약 우선순위, 사용자 값, 자리 값 목록, 조건 상태, 무효화 구독 하나.

### 4.3 등록과 해제

| 함수 | 동작 |
|---|---|
| `Register(component)` | 컴포넌트의 정의로 객체를 만들고 묶는다. 이미 등록됐으면 `AlreadyExists`, World에 등록하지 않았거나 나가는 중인 컴포넌트면 `NotReady` |
| `Create(template, transform, ownerData)` | 컴포넌트 없는 객체를 만든다 |
| `Unregister(component)` | 묶음을 푼다. 모음에 든 객체(7.4절)면 객체는 남고, 아니면 없앤다 |
| `Destroy(handle)` | 없앤다. 컴포넌트가 묶였으면 먼저 푼다 |
| `SetTransform(handle, transform)` | 옮기고 공간 색인을 고친다 |

없애는 순서:

1. "없애는 중" 표시를 켠다. 이때부터 예약·점유·켜기·찾기는 이 객체를 없는 것으로 본다(`StaleHandle`). 겹친 `Destroy`·`Unregister`는 아무것도 하지 않고 성공이다. 이미 있는 예약의 `ReleaseSlot`과 자리 값 읽기는 된다.
2. 컴포넌트가 묶였으면 `ComponentUnbound`를 보낸다. 컴포넌트는 이것까지 받는다. 조건을 비활성화하고(주인 Actor가 아직 보인다), 밀린 이동을 읽어 마지막 위치를 남긴 뒤 묶음을 푼다.
3. 색인에서 뺀다.
4. 예약·점유한 자리를 번호 순서로 중단한다(4.5절).
5. `ObjectDisabled` event를 보낸다. 이미 꺼진 객체여도 보낸다(UE와 같다).
6. 세대를 올리고 자리를 돌려준다.

그래서 레벨을 언로드하면 예약이 취소되고, 그 자리를 쓰던 AI task가 중단된다(EIP 24.3절). UE는 1이 없어서, 중단 알림을 받은 쪽이 이미 지나간 자리를 다시 예약하면 그 예약이 알림 없이 사라진다.

### 4.4 예약

`ClaimSlot(slot, priority, userData)` → `Result<SmartObjectClaimHandle>`.

1. handle이 옛것이면 `StaleHandle`이다.
2. 받을 수 있는 조건: 자리와 객체가 켜져 있고, 비었거나, `Claimed`이면서 지금 우선순위가 요청보다 낮다. 꺼진 것을 먼저 보고 `NotReady`, 그다음 `Busy`다. `Occupied`는 빼앗지 못한다.
3. 빼앗는 경우 앞 예약을 중단한다(4.5절). 알림을 받은 쪽이 객체를 없애거나 먼저 예약했을 수 있으므로 1–2를 다시 본다. 그사이 다른 쪽이 예약했으면 우선순위가 낮아도 `Busy`다. 한 번의 호출이 두 번 빼앗지 않는다.
4. 새 사용자 번호로 예약하고 `SlotClaimed`를 보낸다. 보낸 뒤 그 예약이 이미 풀렸으면 `StaleHandle`이다.

우선순위(`SmartObjectClaimPriority`)는 UE 순서 `None`·`Low`·`BelowNormal`·`Normal`·`AboveNormal`·`High`다.

`userData`는 `InstancedStruct<>`다. `SmartObjectActorUser{ObjectHandle actor}`를 넣으면 event의 `interactor`가 그 Actor다.

### 4.5 점유·해제·중단

- `OccupySlot(claim, behaviorClass)` → `Result<SmartObjectOccupancy>`: 예약한 사용자가 `Claimed` 자리를 `Occupied`로 바꾼다. 객체가 꺼졌으면 `NotReady`, 그 클래스의 행동이 없으면 `NotFound`, 상태나 사용자가 다르면 `InvalidArgument`다. `SlotOccupied`를 보낸 뒤 그 예약이 풀렸으면 `StaleHandle`이다. `SmartObjectOccupancy`는 행동과 template의 `SharedPtr`를 같이 가지므로 객체가 없어져도 행동을 읽을 수 있다.
- `ReleaseSlot(claim)`: 예약이나 점유를 푼다. 다른 사용자의 것이면 Error 뒤 `InvalidArgument`다. 이미 빈 자리면 로그 없이 `InvalidArgument`다. 중단을 들은 쪽이 먼저 푸는 일이 흔하기 때문이다. 무효화 알림은 보내지 않는다.
- `SetSlotInvalidated(claim, delegate)`·`ClearSlotInvalidated(claim)`: 예약이 밖에서 끊길 때 한 번 부를 것을 둔다. 끊기는 경우는 둘이다: 객체가 없어짐, 더 높은 우선순위가 빼앗음. UE와 달리 지금 예약한 사용자만 두거나 지울 수 있다.
- 해제하면 사용자 번호·값·우선순위와 무효화 구독을 비운다. 자리 값(4.8절)도 비운다. UE는 자리 값을 남긴다. 다음 사용자가 앞 사용자의 값을 보게 된다.

중단의 순서:

1. 무효화 구독을 지역 변수로 옮긴다. 실행 중인 delegate를 옮기거나 없애면 Fatal이기 때문이다.
2. 예약이 아직 유효한 상태로 구독을 (claim, 자리 상태)로 부른다. 받는 쪽은 이 안에서 자리 값과 위치를 읽고 `ReleaseSlot`을 불러도 된다.
3. handle로 자리를 다시 찾는다. 같은 사용자가 아직 가지고 있으면 비우고 `SlotReleased`를 보낸다. 받는 쪽이 이미 풀었으면 끝이다. 그래서 `SlotReleased`는 늘 한 번이다. UE는 두 번 나갈 수 있다.

자리를 끄는 것은 예약을 끊지 않는다(UE와 같다). 쓰던 쪽이 `SlotDisabled` event를 받고 지금 값(`IsSlotEnabled`)을 물어 정한다(4.8절).

### 4.6 켜고 끄기

- `SetEnabledForReason(handle, reason, enabled)`: 까닭 태그마다 1bit다. 하나라도 꺼져 있으면 객체는 꺼진다. `SetEnabled(handle, enabled)`는 native 태그 `SmartObject.EnabledReason.Gameplay`를 까닭으로 쓴다. 이 까닭은 늘 자리(bit 0)가 있다. 까닭은 World마다 이것까지 16개고, 넘으면 Error 뒤 `CapacityExceeded`다(SMOD8). 끈 적 없는 까닭으로 켜는 것은 할 일이 없어 성공이고 까닭의 자리를 쓰지 않는다.
- 객체와 자리마다 마지막에 알린 값을 둔다. 알린 값과 지금 값이 다를 때만 `ObjectEnabled`·`ObjectDisabled`를, 이어서 자리마다 `SlotEnabled`·`SlotDisabled`를 보낸다. 자리의 값은 객체와 합친 값이다. 객체가 꺼진 동안 자리를 바꿨다 되돌리면 아무 일도 없던 것과 같다.
- 보내는 동안 객체의 켜짐을 다시 알리면 바깥 loop는 남은 자리 event를 보내지 않는다. 안쪽 호출이 자리까지 알렸다. 알린 횟수로 안다.
- `SetSlotEnabled(slot, enabled)` → `Result<bool>`: 자리 단위다. 자리 자신의 이전 값을 돌려준다. UE는 객체와 합친 값을 돌려주어, 객체가 꺼진 동안 바꿨다 되돌리면 자리가 꺼진 채 남는다.
- `IsEnabledForReason(handle, reason)`.

### 4.7 찾기

`SmartObjectRequestFilter`: `userTags`, `claimPriority`(Normal), `activityRequirements`(`TagQuery`), `behaviorClasses`, `evaluateConditions`(참), `includeClaimedSlots`(거짓), `includeDisabledSlots`(거짓), `predicate`(코드 전용, 저장하지 않음).

| 함수 | 뜻 |
|---|---|
| `FindSmartObjects(box, filter, user, out)` | 상자 안에 원점이 든 객체의 맞는 자리 모두 |
| `FindSmartObject(box, filter, user)` | 그 첫 결과. 없으면 빈 값 |
| `FindSmartObjectsInActors(actors, filter, user, out)` | 준 Actor들의 컴포넌트만 |
| `FindSlots(handle, filter, user, out)` | 객체 하나의 자리 |
| `FilterByConditions(slots, user)` | 이미 찾은 목록을 선택 조건으로만 거른다. 없어진 자리도 뺀다. 순서는 남고 켜짐과 예약은 보지 않는다 |

순서(UE `FindSlotsInternal`): 객체가 켜짐 → predicate → 정의 거르기(사용자 태그·행동 클래스·활동 태그) → 객체 조건 → 자리마다 켜짐·예약 상태·자리 조건. 꺼진 객체는 `includeDisabledSlots`여도 거른다. 이 값은 켜진 객체의 꺼진 자리에만 쓴다. 정의 거르기의 결과는 한 번 찾는 동안 template마다 한 번만 계산한다. 결과 순서는 SMOD7이다.

찾기 전에 밀린 이동(4.9절)을 색인에 반영한다. 색인을 옮기지 못하면(할당 실패) 다음 찾기나 Tick에서 다시 하고, 실패가 이어지는 동안 객체마다 한 번 Error를 남긴다. World 하나의 객체는 2^24개까지고 넘으면 `CapacityExceeded`다. 찾기는 상태를 바꾸지 않는다. 조건을 처음 평가하면 그 조건이 활성화될 수 있다(4.10절).

진단: `#if ROCKS_WITH_EDITOR_DATA`가 아니라 개발 빌드에서 `filter.rejections`에 목록을 주면 거른 까닭을 객체·정의·자리로 나눠 적는다(UE `DebugRejections`).

### 4.8 태그·event·자리 값

- `AddTag`·`RemoveTag`(객체), `AddSlotTag`·`RemoveSlotTag`(자리). 실제로 바뀔 때만 `TagAdded`·`TagRemoved` event가 난다.
- `SendSlotEvent(slot, tag, payload)`: 자리에 게임 event를 보낸다. 까닭은 `Event`다.
- 태그가 바뀌면 그 태그를 읽는 조건의 캐시를 먼저 지우고 event를 보낸다. event를 받는 쪽이 그 안에서 찾아도 새 답이다. 조건은 공개 event가 아니라 subsystem 안의 목록에 등록한다.
- event는 `SmartObjectEvent{object, slot, reason, tag, payload}` 하나고, 객체마다 `MulticastDelegate`가 하나 있다. `Subscribe(handle, delegate)`·`Unsubscribe`로 다룬다. 객체가 없어지면 구독도 없어진다. delegate는 `SharedPtr`로 따로 할당하고 보내는 동안 지역 사본을 쥔다. 받는 쪽이 객체를 없애거나 저장소가 커져도 안전하다.
- 앞에서 받은 쪽이 event 안에서 상태를 다시 바꾸면 안쪽 event가 먼저 간다(UE multicast와 같다). 예: 첫 구독자가 `ObjectDisabled` 안에서 다시 켜면 둘째 구독자는 `ObjectEnabled` 뒤에 `ObjectDisabled`를 받는다. 그래서 받는 쪽은 까닭이 아니라 지금 값으로 정한다. SMO6도 이 규칙을 따른다.
- 자리 값: `SetSlotData(claim, InstancedStruct<>)`(형식마다 하나, 같은 형식이면 바꾼다), `ReadSlotData<T>(slot, fn)`. 정의 값은 `ReadSlotDefinitionData<T>(slot, fn)`이다.

event의 까닭과 payload:

| 까닭 | `slot` | `payload` |
|---|---|---|
| `SlotClaimed`·`SlotOccupied`·`SlotReleased` | 자리 | 그 예약의 사용자 값 |
| `SlotEnabled`·`SlotDisabled` | 자리 | 없음 |
| `ObjectEnabled`·`ObjectDisabled` | 없음 | 없음 |
| `TagAdded`·`TagRemoved` | 자리 태그면 자리 | 없음. `tag`가 그 태그 |
| `ComponentBound`·`ComponentUnbound` | 없음 | 없음. 모든 객체에 보낸다 |
| `Event` | 자리 | 보낸 값 |

고치기 금지 구간: `Read*`의 `fn`, 찾기의 `predicate`, 조건의 `Activate`·`Evaluate`·`Deactivate`. 순회하거나 빌려준 상태이므로 그 안에서 subsystem을 고치는 함수를 부르면 Error 뒤 `Busy`다. event와 무효화 알림 안에서는 모두 부를 수 있다.

### 4.9 컴포넌트

`SmartObjectComponent`(`SceneComponent` 파생): 정의 에셋 참조 하나와 event를 가진다.

- 정의를 로드한 뒤 게임이 시작했으면 등록한다. 게임이 끝나거나 없어지거나 레벨이 언로드되면 해제한다.
- 움직이면 객체도 옮긴다. 객체의 transform은 컴포넌트의 월드 위치·회전·크기를 성분별로 읽은 것이다(UE `FTransform`과 같이 shear는 버린다). UE는 자동으로 하지 않아서 움직이는 객체의 자리가 옛 위치에 남는다. 이동은 모아 두고, 다음 찾기나 위치 읽기 앞에서 한꺼번에 반영한다. 아무도 찾지 않으면 subsystem의 Tick에서 반영한다.
- `SetDefinitionAsset`은 에셋을 로드하고, `SetDefinition`은 코드로 만든 실행 사본을 둔다. 등록한 동안에는 둘 다 Warning 뒤 `Busy`고(UE는 무시한다) 편집기에서도 바꿀 수 없다. 등록한 동안 undo로 바뀐 에셋 참조는 다음 등록부터 쓴다: 그때 새로 로드하고, 끝나면 등록한다.
- 정의를 기다리는 동안 소유 Actor는 시작하지 않는다. 로드 실패는 Warning이고 정의가 없는 것과 같다. 같은 에셋을 쓰는 컴포넌트는 실행 사본을 나눈다.
- 등록한 동안 정의가 다시 저장되면 쓰던 정의를 그대로 쓰고, 다음 등록이 새 정의를 쓴다(subsystem에서 풀었다가 다시 등록해도 같다). 예약한 자리가 바뀌지 않게 하려는 것이다. 앞의 정의가 틀려 등록하지 못했으면 새 정의로 바로 등록한다. 게임이 없애거나 푼 객체는 다시 등록하지 않고 정의만 바꿔 둔다. 새 정의를 읽지 못하면 가진 것을 계속 쓴다. 모음(7장)도 같다.
- `onSmartObjectEvent(change, interactor)`를 C++과 Sparks에 보낸다. `change`는 `SmartObjectEvent`다. `event`는 Sparks 예약어라 인자 이름으로 쓸 수 없다.
- 끝나는 까닭마다 다르다: 레벨 언로드는 `Unregister`, Actor나 컴포넌트의 파괴는 모음 객체라도 `Destroy`, World의 끝은 4.2절이 모두 없앤다.
- Actor 단위 도우미(`SetActorSmartObjectsEnabled`·`SetActorSmartObjectsEnabledForReason`)는 그 Actor의 모든 `SmartObjectComponent`의 객체에 부르고, 바꾼 객체 수를 돌려준다.
- `SetSmartObjectEnabled(enabled)`·`SetSmartObjectEnabledForReason(reason, enabled)`·`IsSmartObjectEnabled()`를 스크립트에 연다.

에디터 World에서는 등록하지 않는다. 편집기 표시는 정의에서 바로 그린다.

### 4.10 선택 조건(SMO4)

`SmartObjectConditionSchema`의 문맥 data(UE `SmartObjectWorldConditionSchema`):

| 이름 | 종류 | 형식 |
|---|---|---|
| `UserActor` | Dynamic | Actor |
| `SmartObjectActor` | Persistent | Actor |
| `SmartObjectHandle` | Persistent | `SmartObjectHandle` |
| `SlotHandle` | Persistent | `SmartObjectSlotHandle` |

서비스로 `SmartObjectSubsystem`과 `World`를 준다. 사용자 값 struct의 멤버는 이름(대소문자는 보지 않는다)과 형식이 같은 문맥 data에 자동으로 들어간다. Actor data에는 `WeakObjectRef` 멤버가 들어가고, 없어진 Actor면 비어 있다. 예: 파생 스키마가 `Mood` struct를 더하고 사용자 값에 `Mood mood`를 두면 조건이 읽는다. 짝짓기는 한 번 찾는 동안 정의마다 한 번 계산한다. Persistent data는 찾는 객체의 것이라 사용자 값의 같은 이름 멤버가 덮지 않는다. UE는 거르기에서는 시스템 값이 이기지만 찾기에서는 사용자 값이 덮는다. 활성화 동안 바뀌지 않는다는 약속이 깨져 다른 객체의 답이 캐시되므로 따르지 않는다.

- 활성화: 객체를 만들 때 주인 Actor가 있으면 바로, 없거나 실패했으면 처음 평가할 때 한다.
- 컴포넌트가 묶이거나 풀리면 `SmartObjectActor`가 바뀐다. 그때 객체와 모든 자리의 조건을 비활성화하고, 다음 평가에서 새 값으로 활성화한다. Persistent 값은 활성화 동안 바뀌지 않는다는 약속(2.2절)을 지키기 위해서다.
- 주인 Actor가 없는 객체: `SmartObjectActor`를 꼭 쓰는 조건은 활성화에 실패해 거짓이다. 다른 조건은 평가한다. UE는 주인 Actor가 없으면 모두 거짓이다.
- 객체 조건은 `SlotHandle` 없이 평가한다.
- 조건은 객체 수명 동안 활성이다. 만들기는 조건 상태도 같이 만들고, 못 만들면 객체를 만들지 않는다. 모든 콜백은 고치기 금지 구간이다(4.8절).
- 태그 구독: 조건은 `WatchTags`·`WatchSlotTags`로 무효화 손잡이를 맡기고 `UnwatchTags`로 푼다. 게임이 만든 조건도 쓸 수 있다.
- 기본 조건 셋: `MatchObjectTagsCondition`(객체 태그), `MatchSlotTagsCondition`(자리 태그), `MatchActorTagsCondition`(주인 Actor의 태그 — `FindTagOwner`로 찾는다). 앞의 둘은 태그가 바뀔 때 캐시를 무효화한다(4.8절). 셋째는 Actor의 태그가 바뀐 것을 알 길이 없어 매번 평가한다. UE는 ability system이 있을 때만 캐시한다. CR45가 생기면 맞춘다.
- 셋 모두 빈 질의나 깨진 질의는 만들기 Error다. UE는 `MatchActorTagsCondition`만 활성화에서 실패한다.
- `MatchActorTagsCondition`의 Actor, 거기 붙은 컴포넌트, Pawn이면 그 PlayerState 가운데 어디에도 `ITagOwner`가 없으면 조건마다 한 번 Error를 남기고 거짓이다.

### 4.11 시험

- 예약: 상태 3 × 켜짐 2 × 우선순위 비교 3의 모든 조합. 빼앗을 때 알림 순서(무효화 → 해제 → 예약).
- 없애기: 무효화 알림 안에서 같은 객체의 앞 자리와 뒤 자리를 예약하면 `StaleHandle`이다. 그 안의 `Destroy`는 겹치지 않는다. 받는 쪽이 `ReleaseSlot`을 불러도 `SlotReleased`는 한 번이고, 알림 안에서 자리 값을 읽을 수 있다.
- 고치기 금지 구간마다 하나씩 `Busy`.
- World: 시작 전 등록, 끈 CVar, 끝나는 동안의 등록과 예약, 남은 객체의 정리 순서.
- 되부르기: 무효화·해제·예약·끄기 알림 안에서 객체를 없애기, 같은 자리를 예약하기, 다른 객체를 1,000개 등록하기(저장소가 옮겨진다). 옛 handle은 모두 `StaleHandle`이다.
- 해제: 다른 사용자, 두 번 해제, 옛 예약의 handle로 새 예약을 풀지 못함.
- 켜고 끄기: 까닭 둘이 겹칠 때 event는 한 번, 17번째 까닭. `SlotDisabled` 안에서 다시 켜기. 객체가 꺼진 동안 자리를 바꿨다 되돌리기.
- 찾기: 거르는 줄마다 하나, 결과 순서, 상자 경계(경계 위는 밖), 원점이 자리에서 먼 객체, 없앤 자리를 다시 쓴 뒤의 순서, 움직인 바로 뒤의 위치, 정의가 같은 객체 100개에서 정의 거르기가 한 번인지.
- 언로드: 예약한 객체의 레벨을 내리면 무효화 알림이 한 번 온다.
- 조건: 자리 태그를 바꾸면 다음 찾기에 반영된다. `TagAdded` 콜백 안의 찾기도 새 답이다. 바뀌지 않으면 조건을 다시 부르지 않는다. 활성화 실패는 통과가 아니라 거부다(SMOD5). 묶기 전에 평가하고 묶은 뒤 다시 평가하면 새 Actor를 보는지는 모음 객체가 생기는 SMO8에서 본다.
- 없애는 중에 읽은 위치는 마지막으로 움직인 곳이다. 색인을 옮기지 못한 객체는 다음에 다시 옮긴다.
- 등록 해제 뒤 event 구독과 조건 구독이 남지 않는다. 앞 조건이 활성이 된 뒤 다음 조건이 실패하기를 되풀이해도 구독이 쌓이지 않는다.
- 조건의 할당 실패: 상태를 만들지 못하면 객체도 없다. 찾는 중의 실패는 거부거나 오류고, 메모리가 돌아오면 다시 옳다.
- 문맥: 사용자 값이 Persistent data를 덮지 못하고, 클래스가 다른 객체는 들어가지 않는다. World의 끝과 시작 실패에서 활성화와 비활성화의 수가 같다.

### 4.12 진단

편집기, 게임플레이 디버거, 콘솔 명령이 쓰는 읽기 함수다. 디버거의 `SmartObject` 항목은 [게임플레이 디버거 4.4절](../GameplayDebugger/04-SystemCategories.ko.md)에 있다.

- `AppendObjects(out)`: 살아 있는 객체의 handle을 등록한 순서로 `out` 뒤에 붙인다. 저장소를 순회하는 동안 콜백을 부르지 않으므로, 받은 handle로는 모든 함수를 부를 수 있다. 할당에 실패하면 `out`은 그대로다.
- `ReadTags(object, fn)`: 객체의 실행 태그다. `ReadSlotTags`와 같은 규칙이다.
- `AppendDisabledReasons(object, out)`: 객체를 끈 까닭의 태그다. 게임 규칙의 까닭이 먼저이고 나머지는 이 World에서 처음 쓴 순서다. 태그 사전에 없는 까닭은 빈 태그다.
- `CollectionEntryCount()`: 모음이 남기는 객체의 수다. `RegisteredComponentCount()`: 객체와 묶인 컴포넌트의 수다. 시작을 기다리는 컴포넌트는 세지 않는다.
- 설정: CVar `smart_object.debugger_distance`(기본 5,000cm)는 디버거의 항목이 객체를 그리는 거리다.

시험: 없앤 자리를 다시 쓴 뒤의 순서, `out`에 든 것이 남는지, 까닭의 순서와 옛 handle, 태그를 읽는 동안의 표지, 시작 앞뒤의 컴포넌트 수, 모음 항목의 수.
