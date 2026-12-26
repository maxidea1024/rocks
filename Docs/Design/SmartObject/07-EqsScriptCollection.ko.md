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
- UE의 `FindSmartObjectsInTargetingRequest`는 Targeting 시스템이 없어서 뺀다. handle을 문자열로 바꾸는 함수는 없다. 번호는 실행마다 달라 스크립트가 쓸 일이 없고, 진단에는 `smart_object.dump`를 쓴다(8.6절). 정의 에셋의 입구를 읽는 함수(`GetNumSlotEntrances` 등)는 정의가 Sparks에 열린 에셋이 아니라서 뺀다.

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

### 7.3 정의 매개변수(SMO8a)

벤치 정의 하나로 자리의 활동 태그나 행동의 값만 다르게 쓴다. 정의가 매개변수와 binding을 갖고, 컴포넌트가 매개변수의 값을 바꾼다.

**정의가 저장하는 것**(`SmartObjectDefinition`):

| 필드 | 뜻 |
|---|---|
| `parameters` | 매개변수의 이름·형식·기본값(`PropertyBag`). |
| `parameterBindings` | 매개변수를 넣을 자리의 목록(`SmartObjectParameterBinding`) |

`SmartObjectParameterBinding`(struct): `source`(묶음 안 경로 — 첫 단계는 매개변수의 id), `target`(값을 받을 객체 — 정의 자신이거나 정의의 하위 객체: 자리, 조건, 행동), `path`(그 객체 안 경로). 경로 한 단계는 `PropertyBindingSegment`(필드 id, 배열 원소 번호, 담긴 struct 형식)다. StateTree의 `StateTreeBindingSegment`를 `PropertyBinding` 모듈로 옮긴 것이고 형식 id는 그대로다.

**컴포넌트가 저장하는 것**(`SmartObjectComponent`): `definitionParameters` 하나다. 형식은 struct `SmartObjectDefinitionParameters`이고, 값 묶음 `values`와 바꿀 매개변수의 id 목록 `overrides`를 갖는다. 규칙은 StateTree의 것(StateTree 11.17절)과 같다: 목록에 없는 매개변수는 정의의 기본값이고, 기본값이 바뀌면 따라간다. 코드에서는 `SetDefinitionParameters(parameters)`로 통째로 둔다. 등록한 동안에는 `Busy`다(4.9절과 같다). 코드가 `SetDefinition`으로 준 실행 사본에는 적용하지 않는다. 그 사본은 만들 때 이미 매개변수를 넣었다.

**적용.** UE는 바꾼 값마다 정의 에셋을 World 안에 복제하고 복제본에 값을 쓴다. Rocks도 복제본에 쓰지만 실행 사본을 만드는 동안만 둔다.

1. 정의의 기본값에 바꿀 값을 얹는다. 정의에 없는 id와 형식이 다른 값은 Warning이고 기본값을 쓴다. 저장한 struct의 형식이 이제 없어도 그렇다.
2. binding이 있으면 정의와 그 하위 객체를 같은 Registry의 임시 패키지에 복제한다(`ObjectGraph`). 정의 밖을 가리키는 참조는 그대로 둔다. 예: 행동이 가리키는 StateTree. 저장하지 않는(`Transient`) 값은 복제본에 오지 않는다. binding이 없으면 복제하지 않는다. 복제할 객체의 수에는 직렬화의 기본 한도를 적용하지 않는다. 자리가 많은 정의도 매개변수를 쓸 수 있다.
3. binding을 목록 순서대로 복사한다. 복사할 수 있는지와 수의 변환은 `PropertyCopyRules`를 따른다(StateTree 7.7절).
4. 복제본을 검사하고(3.6절) 실행 사본을 만든 뒤 복제본을 버린다.

- 바꾼 값이 없어도 기본값을 적용한다. 매개변수의 기본값과 자리의 값이 다르면 매개변수가 이긴다(UE와 같다).
- 원래 정의는 고치지 않는다. 편집기가 연 에셋일 수 있다.
- 만든 사본은 `Parameters()`로 적용한 값을 준다.

**나눠 쓰기.** 값이 같은 컴포넌트는 사본 하나를 같이 쓴다. 정의 에셋마다 약한 참조의 목록을 두고, 바꿀 값을 얹은 묶음의 해시와 값이 모두 같은 사본을 찾는다. 그래서 기본값과 같은 값을 준 컴포넌트는 바꾸지 않은 컴포넌트와 같은 사본을 쓴다. UE는 해시만 비교한다. 아무도 쓰지 않는 사본은 바로 없어지고, 목록의 빈 칸은 다음에 더할 때 지운다.

- 비교하지 못하면(예: 형식이 비교를 지원하지 않음) Warning이고, 그 컴포넌트는 자기 사본을 따로 만든다.
- 만들지 못한 결과는 목록에 두지 않는다. 같은 값을 쓰는 다음 컴포넌트가 다시 만들어 보고 같은 오류를 알린다.
- 편집기에서 에셋을 그 자리에서 고치면, 고치기 전의 사본을 쓰는 컴포넌트가 있는 동안에는 새로 온 컴포넌트도 그 사본을 쓴다. 에셋을 다시 로드하면 새 사본을 만든다.

**잘못된 binding은 만들기 Error다**(3.6절의 목록에 더한다):

- `UnsupportedParameter`: World의 객체를 가리키는 매개변수다(아래).
- `UnknownParameter`: `source`의 첫 단계가 매개변수에 없다.
- `InvalidBindingTarget`: `target`이 비었거나 정의의 것이 아니다.
- `InvalidBindingPath`: 경로를 풀지 못하거나 비었다. 배열 원소 번호가 범위 밖이거나 담긴 struct의 형식이 다른 경우와, 읽기 전용(`ReadOnly`)·저장하지 않는(`Transient`)·편집기 전용(`EditorOnly`) 필드도 그렇다. 실행 때의 schema에는 `Edit` 표시가 없어 그것은 보지 않는다.
- `ReservedBindingTarget`: 정의의 `parameters`·`parameterBindings`·`conditionSchema`, 조건 스키마 객체의 모든 필드, 자리의 `id`. 정체와 매개변수 자신은 바꾸지 못한다.
- `IncompatibleBinding`: 형식이 맞지 않는다. 하위 객체를 담은 칸(자리·행동·조건의 목록)도 그렇다. 목록을 바꾸는 매개변수는 없다.
- `RejectedBindingValue`: 형식은 맞지만 받는 쪽의 값 검사(`Validate`)가 거절했다. 컴포넌트가 바꾼 값 때문에도 난다.
- `RepeatedBinding`: 같은 객체의 같은 경로에 두 번 쓴다. 한쪽이 다른 쪽을 품는 경로(태그 목록과 그 원소)는 되고, 뒤의 것이 이긴다.

검사는 매개변수를 넣은 결과를 본다. 기본값이 자리를 못 쓰게 만들면 자리의 Error가 난다. 정의를 복제하지 못하면(예: 파괴된 자리를 가리킴) 원래 정의의 Error를 알린다.

**받지 않는 매개변수.** World의 객체를 가리키는 형식(`Object`)과 그런 참조를 담은 struct. 정의의 사본은 World마다가 아니라 에셋마다 나눈다. UE는 World마다 복제해서 받는다. 필요하면 사용자 값(4.10절)으로 준다.

**UE와 다른 것.**

| 자리 | UE | Rocks |
|---|---|---|
| 복사하지 못한 binding | 로그를 남기고 그대로 쓴다 | 만들기 Error다 |
| 형식이 다른 묶음 | Error 로그 | 그 값만 Warning이고 기본값을 쓴다 |
| 객체 매개변수 | 받는다 | 받지 않는다(위) |

시험: 자리·정의·조건·행동·`definitionData` 안의 값, 수의 변환, 배열 원소, 기본값만 있는 정의, 바꾼 값과 바꾸지 않은 값, 모르는 id와 다른 형식, 값이 같은 컴포넌트 둘과 다른 컴포넌트, 기본값과 같은 값을 준 컴포넌트, 원래 정의가 그대로인지, 정의 밖 참조가 그대로인지, 만든 뒤 복제본이 남지 않는지, 위의 Error마다 하나, 직렬화의 기본 한도보다 자리가 많은 정의, 할당 실패를 차례로 넣었을 때 `OutOfMemory`만 나고 남는 객체가 없는지.

### 7.4 모음(SMO8b)

월드 스트리밍에서 언로드된 셀의 객체도 찾고 예약하게 하는 목록이다(UE `ASmartObjectPersistentCollection`). 예: 마을에 가까이 가기 전에 군중이 벤치를 예약한다.

쓰는 법: 레벨에 `SmartObjectCollection` Actor를 하나 놓고, 넣을 컴포넌트의 `canBePartOfCollection`(거짓)을 켠다. 레벨을 저장하면 목록이 채워진다.

#### 데이터

- `SmartObjectCollection`(Actor): 공간 로드를 끈다. 스트리밍 레벨에서 늘 로드되는 본문에 남는다. 목록은 `SmartObjectCollectionComponent`가 가진다.
- `SmartObjectCollectionEntry`: 대상 컴포넌트(`SoftEntityId`), 정의 에셋, 바꾼 매개변수(7.3절), 월드 transform. 경계와 태그는 두지 않는다. 정의에서 다시 계산하므로 저장 뒤에 정의를 고쳐도 낡지 않는다. UE는 목록에도 적어 둔다.
- 목록은 편집기에서 읽기 전용이고 (entity, 경로) 순으로 둔다. 같은 레벨을 다시 저장하면 byte가 같다.

#### 저장할 때 모으기

쿠킹이 아니라 저장이 모은다. 쿠킹은 prefab 배치를 펼치지 않아 그 안의 컴포넌트를 볼 수 없다. 저장하는 편집 World에는 펼친 Actor가 있다. UE도 편집기에서 모은다.

- 컴포넌트에 가상 함수 `Component::OnLevelSaving()`을 더한다(UE `PreSave`). 에디터 데이터가 있는 빌드에만 있다. `World::NotifyLevelSaving(level)`이 그 Level의 컴포넌트마다 부른다. 저장·레벨 사본·Tryout이 배치 기록을 맞추기 앞에 부른다. 함수는 자기 필드만 고친다. 도는 편집 World의 모음은 객체도 다시 등록하므로(8.5절) Smart Object의 알림이 간다. 알림을 받은 쪽도 아래 규칙을 따라야 한다. Actor나 컴포넌트를 만들거나 없애면 `Busy`다. 오류는 저장의 실패다.
- 모으는 것: 같은 Level의 `SmartObjectComponent` 가운데 `canBePartOfCollection`이 켜졌고, 정의 에셋이 있고, EditorOnly가 아니고, 월드 층이 모음 Actor와 같은 것. 펼친 prefab의 것도 든다. 레벨 인스턴스 안의 것은 그 Level의 모음에 든다. 정의가 하위 객체 경로면 컴포넌트도 로드하지 않으므로 Warning 뒤 뺀다.
- 월드 층: 두 Actor의 층 집합(에셋 id. 순서와 겹침은 보지 않는다)이 같아야 한다. 층이 꺼지면 모음과 객체가 함께 사라져야 하기 때문이다. 층에 든 Actor를 모으려면 같은 층들에 든 모음을 하나 더 놓는다. 배치에서 펼친 Actor는 스트리밍처럼 배치의 첫 Actor의 층을 쓴다(WorldStreaming 2.5절). UE는 층에 든 모음이 그 층 가운데 하나라도 든 Actor를 모은다. 그러면 켜진 층이 서로 다를 때 없는 Actor의 객체가 남으므로 따르지 않는다. `Editor` 종류 층도 층으로 친다. `SmartObjects`는 층 에셋의 종류를 읽지 않는다.
- 한 Level에 월드 층이 같은 모음이 둘 이상이면 Entity GUID가 가장 작은 것만 채우고 나머지는 비운 뒤 Warning을 남긴다. 한 Actor에 둘이면 앞의 컴포넌트만 채운다.

#### 고정 id

`DeriveGuid("Rocks.SmartObjects.CollectionObject.v1", World Entity ID, subPath)`다. 목록의 값은 모음의 Level 기준이다. 레벨 인스턴스면 `World::GetLevelInstanceGuid`로 World Entity ID를 만들고, transform에는 `World::GetLevelTransform`을 적용한다. 스트리밍 셀은 인스턴스 GUID가 없으므로 주 Level과 id가 같다. `canBePartOfCollection`이 켜진 컴포넌트만 등록할 때 id를 계산한다. 등록한 동안에는 바꿀 수 없다(`SetCanBePartOfCollection`이 `Busy`, 편집 거부).

#### 런타임

| 때 | 동작 |
|---|---|
| 모음이 등록됨 | 정의를 모두 로드할 때까지 Actor의 시작을 미룬다. 다 되면 항목마다 컴포넌트 없는 객체를 만든다. 로드하지 못한 항목은 Warning 뒤 건너뛴다. 등록한 동안 정의 에셋의 새 판이 와도 만든 객체는 그대로 두고, 다음에 등록하거나 시작할 때부터 쓴다. 새 판을 읽지 못하면 가진 정의를 계속 쓴다. 같은 id의 객체가 컴포넌트로 이미 등록됐으면 그 객체를 모음에 넣는다. 다른 모음의 객체면 Warning 뒤 건너뛴다 |
| World가 시작함 | 모음을 먼저, 컴포넌트를 그다음에 등록한다 |
| 컴포넌트가 등록됨 | 같은 id의 객체가 있으면 묶는다. 위치는 컴포넌트의 것으로 옮긴다. 조건을 비활성화한 뒤 새 주인으로 활성화하고 `ComponentBound`를 보낸다 |
| 정의가 목록과 다름 | 저장한 뒤 바뀐 것이다. Warning을 남기고 옛 객체를 없앤 뒤 컴포넌트의 정의로 새로 만들어 모음에 넣는다 |
| 레벨이 언로드됨 | `ComponentUnbound`를 보내고, 조건을 비활성화하고, 마지막 위치를 남긴 뒤 푼다. 이어서 점유한 자리만 번호 순서로 중단한다(4.5절). 예약, 태그, 켜짐, 끈 까닭은 남는다(SMOD10) |
| Actor나 컴포넌트가 파괴됨 | 객체를 없앤다(4.3절). 정의를 기다리느라 아직 묶이지 않았어도 없앤다. UE는 모음에 남긴다 |
| 모음이 해제됨 | 묶이지 않은 객체는 없애고, 묶인 객체는 보통 객체가 된다 |
| World가 끝남 | 모음의 객체도 예약까지 모두 중단하고 없앤다 |

- 묶이지 않은 모음 객체도 찾고 예약할 수 있다. 점유는 `NotReady`다. 상호작용할 Actor가 없기 때문이다. UE는 점유를 막지 않는다. 코드가 `Create`로 만든 객체는 원래 컴포넌트가 없으므로 전처럼 점유할 수 있다.
- 레벨이 언로드되는 알림을 받은 쪽이 모음을 풀면 그 객체는 남길 곳이 없으므로 없앤다.
- 한계: 깨어나기 전에(`OnAwake` 앞) 파괴된 Actor와, 모음이 등록되기 전에 파괴된 Actor의 객체는 모음에 남는다. 파괴를 알 컴포넌트가 없기 때문이다. 셀이 다시 로드되면 묶인다.
- 파괴된 Actor의 셀이 다시 로드되면 Actor가 다시 생긴다. 그때는 모음에 없는 보통 객체다.
- 시작에 실패한 World는 컴포넌트처럼 모음도 다시 모은다(4.2절).
- `SmartObjectSubsystem::IsInCollection(handle)`로 모음의 객체인지 안다.
- `SmartObjects`는 WorldStreaming에 기대지 않는다. 셀은 보통 Level처럼 들어오고 나간다.

#### 시험

- 저장: 켠 컴포넌트만 듦, 정의 없음과 EditorOnly 제외, 펼친 prefab, 월드 층, 옮겨 편입한 레벨, 하위 객체 경로의 정의, 다시 저장한 byte가 같음, 모음 둘(한 Actor에 둘도), 레벨 사본과 Tryout, hook의 오류와 구조 변경.
- 묶기: World 시작(실패한 뒤 다시 시작도), 늦은 로드, 컴포넌트가 먼저인 경우, 정의가 다른 경우, 레벨 인스턴스의 id와 transform. 스트리밍 셀은 보통 Level처럼 편입하고 없애므로 Level로 확인한다.
- 알림: 묶고 푸는 알림 안에서 객체를 없애기, 등록을 다시 풀기, 모음을 풀기, 예약을 놓기, 비운 자리를 다시 예약하기.
- 풀기: 옮긴 뒤 바로 언로드된 객체 찾기, 로드 중 파괴. 언로드·Actor 파괴·World 끝·모음 해제에서 예약한 자리와 점유한 자리의 결과. 다시 로드한 뒤 이어지는 예약과 점유. 알림을 받은 쪽이 예약을 풀거나 객체를 없애거나 다시 예약하는 경우.
- 조건: 묶기 전에 평가하고 묶은 뒤, 푼 뒤의 `SmartObjectActor`(4.10절).
- 묶이지 않은 객체의 점유 `NotReady`, 정의 로드 실패.
