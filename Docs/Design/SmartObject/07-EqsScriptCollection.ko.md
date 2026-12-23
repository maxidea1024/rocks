# Smart Object — 7. EQS·스크립트·매개변수·모음

[목차](README.ko.md)

## 7. SMO7·SMO8

### 7.1 EQS(SMO7)

item 형식 `EnvQueryItemTypeSmartObject`(VectorBase 파생)는 SMO6에서 구현했다. 위치와 자리 handle이고, blackboard에는 Vector key에 위치, Struct key(`SmartObjectSlotHandle`)에 handle을 쓴다.

생성기 `EnvQueryGeneratorSmartObjects`(`GameplayInteractions` 모듈):

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `originContext` | Querier | 찾을 상자의 중심. 위치를 내는 context여야 한다 |
| `filter` | 기본값 | 4.7절의 `SmartObjectRequestFilter` |
| `queryBoxExtent` | (2000, 2000, 500) | 상자의 반 크기(cm). 축마다 0보다 큰 유한값이어야 한다. 아니면 만들기 Error다 |
| `onlyClaimable` | 참 | 지금 예약할 수 있는 자리만 낸다 |

- 사용자는 질의의 owner다. owner가 Controller면 그 Pawn이다. filter의 사용자 태그가 비었으면 사용자의 태그를 쓴다. 6.4절의 behavior tree task와 같은 규칙이고, 코드도 같이 쓴다.
- 원점마다 `FindSmartObjects`를 부른다. 원점이 여럿이면 같은 자리를 하나로 합친다. 순서는 처음 나온 순서다.
- `onlyClaimable`이면 `CanClaim(slot, filter.claimPriority)`가 거짓인 자리를 뺀다. UE는 늘 Normal로 본다.
- 자리의 위치를 얻지 못하면(찾은 뒤 없어짐) 그 자리를 뺀다.
- owner가 없거나 World에 subsystem이 없으면 item이 없다. 오류가 아니다(UE와 같다). 목록을 확보하지 못하면 질의가 실패한다.

UE 5.8 원본: `SOM/Private/EnvQueryGenerator_SmartObjects.cpp`·`EnvQueryItemType_SmartObject.cpp`.

시험: 상자 안팎의 자리, filter의 태그·행동, 원점 둘의 겹친 자리, `onlyClaimable`을 켠 것과 끈 것(예약한 자리, 더 낮은 우선순위의 예약), owner가 Controller일 때의 사용자, subsystem 없는 World, 잘못된 크기, 질의 결과로 자리를 고르는 behavior tree task(6.4절)의 끝까지.

### 7.2 Sparks(SMO7)

`GameplayInteractions` 모듈에 둔다(1.3절). `ScriptWorld`에 의존한다.

**부르는 곳.** UE Blueprint는 World subsystem 객체를 얻어 그 함수를 부른다. Sparks에는 그 길이 없고, `World.Audio`·`World.Physics`는 `ScriptWorld`가 아는 것만 연다. 그래서 `World.System<T>()`를 먼저 더한다(ScriptRuntime 15장 19.16절). `T`는 C++ 모듈이 만든 `ScriptWorldSystem` 파생 클래스다. Smart Object의 것은 `SmartObjectSystem`이다.

~~~text
class SeatFinder : AiController {
    async fn SitDown() {
        let objects = World.System<SmartObjectSystem>();
        var search = SmartObjectSearch();
        search.AnyActivityTags.Add(Tag("Activity.Sit"));
        let claim = objects.ClaimNearest(search, Location, vec3(2000, 2000, 500), this) ?? return;
        let handle = objects.Use(this, claim) ?? return;
        await handle.Finished;
    }
}
~~~

**`SmartObjectSystem`의 함수.** 모두 `const` 함수다: 찾는 중에 스크립트 조건이 같은 객체를 다시 부를 수 있어야 한다. 없는 자리나 이미 풀린 예약은 보통 일이라 빈 값이나 거짓이고 로그가 없다. 남이 쓰는 자리와 아직 준비되지 않은 저장소도 그렇다. 잘못된 인자와 할당 실패는 Warning이다. World에 subsystem이 없으면 빈 값이고 Warning은 World마다 한 번이다.

| 함수 | 결과 | C++ |
|---|---|---|
| `Find(search, center, extent, user)` | 자리 배열 | `FindSmartObjects` |
| `FindInActor(search, actor, user)` | `actor`의 자리 배열. Actor 목록을 받는 함수는 두지 않는다: 스크립트가 부르는 엔진 함수는 배열 인자를 아직 받지 않는다(ScriptRuntime EI2f6c) | `FindSmartObjectsInActors` |
| `Slots(object)` | 객체의 모든 자리 | `SlotCount` |
| `IsSameObject(a, b)`·`IsSameSlot(a, b)` | 참이면 같다. Sparks는 struct를 `==`로 비교하지 못한다 | `==` |
| `IsObjectValid(object)`·`IsSlotValid(slot)` | 참이면 등록된 객체와 그 자리다 | `IsValid` |
| `CanClaim(slot, priority)`·`Claim(slot, user, priority)` | 참·예약이나 없음 | `CanClaim`·`ClaimSlot` |
| `ClaimNearest(search, center, extent, user)` | 예약이나 없음. 중심에서 가까운 순으로 예약해 본다 | 6.4절 task의 고르기 |
| `IsClaimValid(claim)`·`Occupy(claim, behavior)`·`Release(claim)` | 참이면 됐다 | `OccupySlot`·`ReleaseSlot` |
| `SlotState(slot)` | 상태나 없음 | `SlotState` |
| `SlotTransform(slot)`·`OwnerActor(object)` | 값이나 없음 | 같은 이름 |
| `SetObjectEnabled(object, enabled)`·`SetObjectEnabledForReason(object, reason, enabled)`·`IsObjectEnabled(object)` | 참이면 됐다 | `SetEnabled` 등 |
| `SetSlotEnabled(slot, enabled)`·`IsSlotEnabled(slot)` | 참이면 됐다 | 같은 이름 |
| `SetActorEnabled(actor, enabled)` | 바꾼 객체 수 | `SetActorSmartObjectsEnabled` |
| `HasTag`·`AddTag`·`RemoveTag`(object, tag), `HasSlotTag`·`AddSlotTag`·`RemoveSlotTag`(slot, tag) | 참이면 있다·바꿨다 | 같은 이름 |
| `SendSlotEvent(slot, tag)` | 참이면 보냈다. 값은 싣지 않는다(`InstancedStruct`는 Sparks 타입이 아니다) | `SendSlotEvent` |
| `FindEntrance(slot, user, locationType, selection, from)` | `SmartObjectEntrance`나 없음 | `FindEntrance`. 확인은 모두 켠다 |
| `SetBlackboardClaim(blackboard, key, claim)`·`BlackboardClaim(blackboard, key)` | 참·예약이나 없음 | Struct key |
| `Use(controller, claim)`·`UseAt(controller, claim)` | `SmartObjectUse`나 없음 | `AiTaskUseSmartObject`. `UseAt`은 걷지 않는다 |

- `user`가 Controller면 그 Pawn이 사용자다. `actor`와 `actors`는 준 Actor 그대로다.
- `ClaimNearest`는 그 사이 남이 예약하거나 꺼지거나 없어진 자리만 건너뛴다. 다른 오류면 멈춘다.
- Sparks는 `slot.SmartObject`와 `claim.Slot`을 읽는다. 자리에서 객체를, 예약에서 자리를 얻는다.
- `SmartObjectSearch`(struct): `userTags`, `anyActivityTags`, `allActivityTags`, `noActivityTags`, `behavior`(`Class<SmartObjectBehaviorDefinition>?`), `claimPriority`(Normal), `evaluateConditions`(참), `includeClaimedSlots`·`includeDisabledSlots`(거짓). `TagQuery`는 Sparks 타입이 아니라서 태그 목록 셋으로 쓴다. 셋은 모두 맞아야 하고, 빈 목록은 보지 않는다. `userTags`가 비면 사용자의 태그를 쓴다.
- `SmartObjectEntrance`(struct): `location`, `rotation`, `tags`, `entrance`(handle).
- `Class<T>`는 full profile의 타입이라, core profile의 패키지는 `behavior`와 `Occupy`를 쓰지 못한다.
- UE의 `FindSmartObjectsInTargetingRequest`는 Targeting 시스템이 없어서 뺀다. handle을 문자열로 바꾸는 함수는 디버그 그리기와 함께 CR23 뒤에 한다(1.1절). 정의 에셋의 입구를 읽는 함수(`GetNumSlotEntrances` 등)는 정의가 Sparks에 열린 에셋이 아니라서 뺀다.

**쓰기의 끝 `SmartObjectUse`.** `Use`가 돌려주는 객체다(UE의 비동기 task node).

- `Finished` event, `IsFinished`, `Succeeded`, `AbortReason`(6.2절의 까닭), `Abort()`.
- `Finished`는 `World.System`의 프레임 자리에서 보낸다. 쓰기가 `Use` 안에서 바로 끝나도 부른 스크립트가 `await`를 건 뒤에 간다. Sparks의 event 대기는 그 뒤의 전달만 받기 때문이다.
- `IsFinished`가 참이 되는 때도 그 자리다. 자리는 그보다 먼저 비었을 수 있다.
- 시스템이 끝을 알린 다음 프레임까지 객체를 붙잡으므로 스크립트가 놓아도 쓰기는 이어진다. Sparks의 참조는 붙잡지 않으므로 그 뒤에는 `null`일 수 있다. 결과는 `Finished`를 기다린 직후에 읽는다. 스크립트를 부른 Actor가 없어져도 이어진다. 멈추려면 `Abort()`를 부른다.
- `Use`가 실패하면(예약이 유효하지 않음, controller에 task 컴포넌트 없음) 없음이고 Warning이다. 예약은 풀렸다. C++와 같다. 조건 안에서 부르면 시작할 수도 예약을 풀 수도 없으므로, 없음과 Warning이고 예약은 그대로다.
- World가 끝나면 알리지 않고 놓는다. 기다리던 스크립트는 World가 끝내며 취소한다.

**컴포넌트 event.** `SmartObjectComponent.onSmartObjectEvent`는 SMO4에서 열었다. 여기서는 `SmartObjectEvent`의 `SmartObject`·`Slot`·`Reason`·`EventTag`를 Sparks에 읽기 전용으로 열고, Sparks handler로 받는 시험을 더한다. `payload`는 받는 동안만 유효한 C++ 값이라 열지 않는다.

**스크립트 조건.** Sparks로 자리의 선택 조건(4.10절)을 만든다. UE에는 없다. StateTree의 스크립트 condition(StateTree 13장)과 같은 모양이다.

- `SmartObjectScriptCondition`(Sparks 기반, 추상): `override fn ReceiveIsMet(user: Actor?, object: SmartObjectHandle, slot: SmartObjectSlotHandle): Result<bool>`. 객체 전체의 조건이면 `slot`은 빈 handle이고 `IsSlotValid(slot)`이 거짓이다. 조건 객체는 World 안에만 있어 `World.System<SmartObjectSystem>()`을 쓸 수 있다(`ScriptWorldAccess` — SparksBinding B1).
- `SmartObjectScriptConditionNode`(`WorldCondition` 파생, 에셋이 가진다): `scriptClass`, `inputs`(`PropertyBag`). 만들 때 클래스가 비었거나 기반 자신이면 Error다.
- 식이 활성화될 때 객체를 하나 만들고 `inputs`를 같은 이름의 필드에 쓴다. 식이 비활성화될 때 없앤다. 객체를 만들지 못하면 활성화 실패고, 활성화 실패는 거부다(SMOD5). 스크립트 클래스를 다시 적용할 때까지 다시 만들지 않으므로 Error도 되풀이하지 않는다. 조건의 Error에는 정의와 입력의 이름이 있다. World가 객체를 만들다 실패했으면 World도 까닭을 한 줄 남긴다.
- 언제 답이 바뀌는지 알 수 없으므로 캐시하지 않는다. 찾을 때마다 부르므로, 자주 찾는 자리에는 C++ 조건이 낫다.
- 오류를 돌려주거나 재정의를 부르지 못하면 Warning을 한 번 남기고 거짓으로 본다. 재정의가 없으면 활성화 실패다. 스크립트 클래스는 정의를 만들 때 아직 등록되지 않았을 수 있다.
- 사용자 값에 `UserActor`로 이어지는 필드가 없으면(4.10절) `user`는 비었다.
- 찾는 동안에는 subsystem을 고칠 수 없다(4.7절). 조건에서 `Claim`이나 `AddTag`를 부르면 거짓이고 subsystem이 Error를 남긴다.
- 조건 안의 찾기가 자기 자리에 닿으면 자기 조건을 다시 묻게 된다. 그 자리는 빠지고 Error가 남는다. 조건에서 찾을 때는 `evaluateConditions`를 끄거나 태그로 자기 자리를 뺀다.
- 평가가 끝나면 조건 객체가 기다리던 비동기 호출을 모두 취소한다. `Awake`와 `Enable`에서 시작한 것도 같다.

**시험.** `World.System`은 ScriptRuntime 15장. 여기서는 Sparks 패키지를 컴파일해 World에서 돌린다: 함수마다 되는 경우와 없는 자리, 예약 경쟁, 태그 목록 셋, `Use`의 성공·걷기 실패·`Abort`·바로 끝나는 tree의 `await`, World 끝, 컴포넌트 event handler, 스크립트 조건의 참·거짓·오류·`inputs`·조건 안의 찾기와 고치기 거부, 자기 자리에 닿는 찾기, 스크립트의 찾기가 부르는 스크립트 조건, 클래스가 나중에 등록된 조건.

### 7.3 정의 매개변수(SMO8)

정의에 `PropertyBag parameters`와 binding 목록을 더하고, 컴포넌트가 값을 바꾼다. 예: 벤치 정의 하나로 자리의 활동 태그만 다르게 쓴다. UE는 바꾼 값마다 에셋을 복제한다. Rocks는 값의 해시마다 실행 사본을 하나 더 만들어 같이 쓴다. binding의 경로·복사는 `PropertyBinding` 모듈을 쓴다. 대상은 자리 필드, 정의 값, 조건·행동의 필드다.

### 7.4 모음(SMO8)

월드 스트리밍에서 언로드된 레벨의 객체도 찾을 수 있게 하는 목록이다(UE `ASmartObjectPersistentCollection`). 예: 마을에 가까이 가기 전에 군중이 벤치를 예약한다.

- 컴포넌트의 `canBePartOfCollection`(거짓)이 켜진 것만 든다.
- 쿠킹이 World마다 목록(고정 id, 정의, transform, 경계, 태그)을 만들어 늘 로드되는 레벨에 둔다. 고정 id는 Entity GUID와 컴포넌트 GUID를 합친 값이다.
- 레벨이 로드되면 컴포넌트가 같은 id의 객체에 묶이고, 레벨이 언로드되면 풀리기만 한다. 그때 점유한 자리는 `SlotInvalidated`로 중단하고, 예약만 한 자리는 남긴다(SMOD10). 객체의 Actor가 파괴되면 모음에서도 없앤다. UE는 파괴된 객체도 모음에 남긴다. 모음에 들지 않은 객체는 4.3절처럼 없어진다.
- 묶임과 풀림은 event `ComponentBound`·`ComponentUnbound`로 안다(4.8절). 조건은 4.10절처럼 다시 활성화한다.
- 시험: 언로드·Actor 파괴·World 끝 셋에서 예약한 자리와 점유한 자리의 결과, 다시 로드한 뒤 이어지는 예약.

쿠킹 단계와 레벨 배치는 월드 스트리밍 세부 설계와 함께 정한다.
