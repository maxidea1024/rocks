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

넷 다 `ROCKS_STRUCT(ScriptType)` 값이다. blackboard의 Struct key, StateTree 문맥 data, Sparks가 그대로 쓴다. 저장하지 않는 값이다. 저장 데이터에 들어가면 로드한 뒤 옛 세대라 무효가 된다.

### 4.2 `SmartObjectSubsystem`

World subsystem이다. 게임 스레드 전용이다. World가 게임을 시작할 때(BeginPlay 전) 준비되고, 그 전에 온 등록은 모아 두었다가 처리한다. CVar `smart_object.enabled`(기본 1)를 0으로 두고 World를 시작하면 등록하지 않는다.

객체마다 가지는 상태: template, 월드 transform, 주인 컴포넌트(약한 handle), 주인 값(`InstancedStruct<>`), 객체 태그, 끈 까닭 16bit, 객체 조건 상태, 자리 목록, 공간 색인 자리, event 구독.

자리마다 가지는 상태: 상태(`Free`·`Claimed`·`Occupied`), 켜짐, 태그, 사용자 번호, 예약 우선순위, 사용자 값, 자리 값 목록, 조건 상태, 무효화 구독 하나.

### 4.3 등록과 해제

| 함수 | 동작 |
|---|---|
| `Register(component)` | 컴포넌트의 정의로 객체를 만들고 묶는다. 이미 등록됐으면 `AlreadyExists` |
| `Create(template, transform, ownerData)` | 컴포넌트 없는 객체를 만든다 |
| `Unregister(component)` | 묶음을 푼다. 모음에 든 객체(7.4절)면 객체는 남고, 아니면 없앤다 |
| `Destroy(handle)` | 없앤다. 컴포넌트가 묶였으면 먼저 푼다 |
| `SetTransform(handle, transform)` | 옮기고 공간 색인을 고친다 |

없애는 순서: 예약·점유한 자리를 모두 중단(4.5절) → `ObjectDisabled` event → 색인에서 뺌 → 조건 비활성화 → 세대 올림. 그래서 레벨을 언로드하면 예약이 취소되고, 그 자리를 쓰던 AI task가 중단된다(EIP 24.2절).

### 4.4 예약

`ClaimSlot(slot, priority, userData)` → `Result<SmartObjectClaimHandle>`.

1. handle이 옛것이면 `StaleHandle`이다.
2. 받을 수 있는 조건: 자리와 객체가 켜져 있고, 비었거나, `Claimed`이면서 지금 우선순위가 요청보다 낮다. 아니면 `Busy`다. 끈 자리는 `NotReady`다. `Occupied`는 빼앗지 못한다.
3. 빼앗는 경우 앞 예약을 중단으로 해제한다(무효화 알림 → `SlotReleased`). 알림을 받은 쪽이 객체를 없애거나 먼저 예약했을 수 있으므로 1–2를 다시 본다.
4. 새 사용자 번호로 예약하고 `SlotClaimed`를 보낸다. 보낸 뒤 그 예약이 이미 풀렸으면 handle은 옛 예약이다. 오류로 바꾸지 않는다.

우선순위(`SmartObjectClaimPriority`)는 UE 순서 `None`·`Low`·`BelowNormal`·`Normal`·`AboveNormal`·`High`다.

`userData`는 `InstancedStruct<>`다. `SmartObjectActorUser{ObjectHandle actor}`를 넣으면 event의 `interactor`가 그 Actor다.

### 4.5 점유·해제·중단

- `OccupySlot(claim, behaviorClass)` → `Result<const SmartObjectRuntimeBehavior*>`: 예약한 사용자가 `Claimed` 자리를 `Occupied`로 바꾼다. 객체가 꺼졌으면 `NotReady`, 그 클래스의 행동이 없으면 `NotFound`, 상태나 사용자가 다르면 `InvalidArgument`다. 돌려준 행동은 객체가 template을 쥔 동안 유효하다.
- `ReleaseSlot(claim)`: 예약이나 점유를 푼다. 다른 사용자의 것이면 Error 뒤 `InvalidArgument`다. 무효화 알림은 보내지 않는다.
- `SetSlotInvalidated(claim, delegate)`·`ClearSlotInvalidated(claim)`: 예약이 밖에서 끊길 때 한 번 부를 것을 둔다. 끊기는 경우는 둘이다: 객체가 없어짐, 더 높은 우선순위가 빼앗음. UE와 달리 지금 예약한 사용자만 두거나 지울 수 있다.
- 해제하면 사용자 번호·값·우선순위와 무효화 구독을 비운다. 자리 값(4.8절)도 비운다. UE는 자리 값을 남긴다. 다음 사용자가 앞 사용자의 값을 보게 된다.

자리를 끄는 것은 예약을 끊지 않는다(UE와 같다). 쓰던 쪽이 `SlotDisabled` event를 보고 정한다.

### 4.6 켜고 끄기

- `SetEnabled(handle, reason, enabled)`: 까닭 태그마다 1bit다. 하나라도 꺼져 있으면 객체는 꺼진다. 기본 까닭은 native 태그 `SmartObject.EnabledReason.Gameplay`다. 까닭은 World마다 16개까지고 넘으면 Error 뒤 `CapacityExceeded`다(SMOD8).
- 객체의 켜짐이 실제로 바뀔 때만 `ObjectEnabled`·`ObjectDisabled`를, 이어서 답이 바뀐 자리마다 `SlotEnabled`·`SlotDisabled`를 보낸다.
- `SetSlotEnabled(slot, enabled)`: 자리 단위다.

### 4.7 찾기

`SmartObjectRequestFilter`: `userTags`, `claimPriority`(Normal), `activityRequirements`(`TagQuery`), `behaviorClasses`, `evaluateConditions`(참), `includeClaimedSlots`(거짓), `includeDisabledSlots`(거짓), `predicate`(코드 전용, 저장하지 않음).

| 함수 | 뜻 |
|---|---|
| `FindSmartObjects(box, filter, user, out)` | 상자 안에 원점이 든 객체의 맞는 자리 모두 |
| `FindSmartObject(box, filter, user)` | 그 첫 결과. 없으면 빈 값 |
| `FindSmartObjectsInActors(actors, filter, user, out)` | 준 Actor들의 컴포넌트만 |
| `FindSlots(handle, filter, user, out)` | 객체 하나의 자리 |
| `FilterByConditions(...)` | 이미 찾은 목록을 선택 조건으로만 거른다 |

순서(UE `FindSlotsInternal`): 객체가 켜짐 → predicate → 정의 거르기(사용자 태그·행동 클래스·활동 태그) → 객체 조건 → 자리마다 켜짐·예약 상태·자리 조건. 정의 거르기의 결과는 한 번 찾는 동안 template마다 한 번만 계산한다. 결과 순서는 SMOD7이다.

찾기는 상태를 바꾸지 않는다. 조건을 처음 평가하면 그 조건이 활성화될 수 있다(4.10절).

진단: `#if ROCKS_WITH_EDITOR_DATA`가 아니라 개발 빌드에서 `filter.rejections`에 목록을 주면 거른 까닭을 객체·정의·자리로 나눠 적는다(UE `DebugRejections`).

### 4.8 태그·event·자리 값

- `AddTag`·`RemoveTag`(객체), `AddSlotTag`·`RemoveSlotTag`(자리). 실제로 바뀔 때만 `TagAdded`·`TagRemoved` event가 난다.
- `SendSlotEvent(slot, tag, payload)`: 자리에 게임 event를 보낸다. 까닭은 `Event`다.
- event는 `SmartObjectEvent{object, slot, reason, tag, payload}` 하나고, 객체마다 `MulticastDelegate`가 하나 있다. `Subscribe(handle, delegate)`·`Unsubscribe`로 다룬다. 객체가 없어지면 구독도 없어진다.
- 자리 값: `SetSlotData(claim, InstancedStruct<>)`(형식마다 하나, 같은 형식이면 바꾼다), `ReadSlotData<T>(slot, fn)`. 정의 값은 `ReadSlotDefinitionData<T>(slot, fn)`이다.

부르는 동안 객체가 없어질 수 있으므로 `fn` 안에서 subsystem을 고치는 함수는 부르지 못한다. 부르면 `Busy`다.

### 4.9 컴포넌트

`SmartObjectComponent`(`SceneComponent` 파생): 정의 에셋 참조 하나와 event를 가진다.

- 정의를 로드한 뒤 게임이 시작했으면 등록한다. 게임이 끝나거나 없어지거나 레벨이 언로드되면 해제한다.
- 움직이면 `SetTransform`을 부른다. UE는 자동으로 하지 않아서 움직이는 객체의 자리가 옛 위치에 남는다. 한 프레임에 한 번으로 모은다.
- 등록한 동안 정의를 바꾸면 Warning 뒤 무시한다(UE와 같다).
- `onSmartObjectEvent(event, interactor)`를 C++과 Sparks에 보낸다.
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

서비스로 `SmartObjectSubsystem`과 `World`를 준다. 사용자 값 struct의 멤버는 이름과 형식이 같은 문맥 data에 자동으로 들어간다. 예: 파생 스키마가 `Mood` struct를 더하고 사용자 값에 `Mood mood`를 두면 조건이 읽는다. 짝짓기는 (사용자 형식, 스키마)마다 한 번 계산해 둔다.

- 활성화: 객체를 만들 때 주인 Actor가 있으면 바로, 없거나 실패했으면 처음 평가할 때 한다.
- 객체 조건은 `SlotHandle` 없이 평가한다.
- 기본 조건 셋: `MatchObjectTagsCondition`(객체 태그), `MatchSlotTagsCondition`(자리 태그), `MatchActorTagsCondition`(주인 Actor의 `ITagOwner` 태그). 앞의 둘은 태그 event로 캐시를 무효화한다. 셋째는 Actor의 태그가 바뀐 것을 알 길이 없어 매번 평가한다. UE는 ability system이 있을 때만 캐시한다. CR45가 생기면 맞춘다.
- `MatchActorTagsCondition`의 빈 질의는 만들기 Error다. UE는 활성화에서 실패한다.

### 4.11 시험

- 예약: 상태 3 × 켜짐 2 × 우선순위 비교 3의 모든 조합. 빼앗을 때 알림 순서(무효화 → 해제 → 예약).
- 되부르기: 무효화·해제·예약·끄기 알림 안에서 객체를 없애기, 같은 자리를 예약하기, 다른 객체를 1,000개 등록하기(저장소가 옮겨진다). 옛 handle은 모두 `StaleHandle`이다.
- 해제: 다른 사용자, 두 번 해제, 옛 예약의 handle로 새 예약을 풀지 못함.
- 켜고 끄기: 까닭 둘이 겹칠 때 event는 한 번, 17번째 까닭.
- 찾기: 거르는 줄마다 하나, 결과 순서, 상자 경계(경계 위는 밖), 움직인 뒤의 위치, 정의가 같은 객체 100개에서 정의 거르기가 한 번인지.
- 언로드: 예약한 객체의 레벨을 내리면 무효화 알림이 한 번 온다.
- 조건: 자리 태그를 바꾸면 다음 찾기에 반영된다. 바뀌지 않으면 조건을 다시 부르지 않는다. 활성화 실패는 통과가 아니라 거부다(SMOD5).
- 등록 해제 뒤 event 구독과 조건 구독이 남지 않는다.
