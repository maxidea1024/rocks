# AI 런타임 — 2. blackboard(AI1)

[목차](README.ko.md)

## 2. blackboard(AI1)

UE 원본: `AI/Classes/BehaviorTree/BlackboardData.h`·`BlackboardComponent.h`·`Blackboard/*.h`·`BehaviorTreeTypes.h`(`FBlackboardKeySelector`), `AI/Private/BehaviorTree/BlackboardComponent.cpp`·`BlackboardData.cpp`·`Blackboard/*.cpp`, `AI/Classes/AITypes.h`(`FAISystem`).

### 2.1 공용 형식

`Ai/AiTypes.h`:

- `AiInvalidLocation`: `Vec3d`의 세 성분이 모두 `float` 최댓값(UE `FAISystem::InvalidLocation = FVector(FLT_MAX)`). `IsValidAiLocation(v)`: 성분마다 `-FLT_MAX < x < FLT_MAX`(UE `IsValidLocation`).
- `AiInvalidRotation`: `Rotator<double>`의 세 성분이 `FLT_MAX`(UE `InvalidRotation`). `IsValidAiRotation(r)`: `r != AiInvalidRotation`(정확 비교 — UE).

`Ai/Blackboard/BlackboardTypes.h`:

- `BlackboardKey = uint16`, `InvalidBlackboardKey = 0xFFFF`, `MaxBlackboardKeys = 0xFFFE`(AID8).
- `MaxBlackboardParentDepth = 64`: 부모 사슬을 걷는 상한이다. UE는 상한이 없고 편집기가 순환만 막는다. Rocks는 깊이를 넘거나 순환하면 무효 에셋이다(2.3절).
- `BlackboardCompare`(Less·Equal·Greater·NotEqual): 값 비교 결과다. UE는 `NotEqual = Greater`(같은 값 1)다. Rocks는 순서 있는 종류(Int·Float·Enum)만 Less·Greater를, 순서 없는 종류는 NotEqual을 돌려준다. `Equal`인지만 보는 UE 호출자(decorator)는 같은 답이다.
- `BlackboardKeyOperation`(Basic·Arithmetic·Text): key 종류가 받는 시험 종류다.
- `BasicKeyOperation`(Set·NotSet), `ArithmeticKeyOperation`(Equal·NotEqual·Less·LessOrEqual·Greater·GreaterOrEqual), `TextKeyOperation`(Equal·NotEqual·Contain·NotContain): ROCKS_ENUM(decorator 속성 — AI4)이다.
- `BlackboardNotificationResult`(RemoveObserver·ContinueObserving), `BlackboardDescription`(OnlyValue·KeyWithValue·DetailedKeyWithValue·Full — UE `EBlackboardDescription`).
- `BlackboardKeyFilter`(native struct): key 선택자의 허용 종류 하나다(2.6절). `keyClass`(key 종류 클래스 TypeId), `baseClass`(Object·Class key), `enumType`(Enum key), `structType`(Struct key — AI1b).

### 2.2 key 종류

`BlackboardKeyType`(ROCKS_CLASS(Abstract), `Object` 파생)은 key 하나의 값 종류와 설정이다. 에셋 패키지의 하위 객체로 `BlackboardEntry::keyType`이 가리킨다. 실행 중 바뀌지 않으므로 함수는 모두 const다. 값은 `BlackboardComponent`의 값 블록에 산다(AID3 — UE `Wrapped*` 갈래와 key instance가 없다).

virtual(UE 같은 이름 함수의 뜻):

| 함수 | 뜻 | 기본 |
|---|---|---|
| `ValueSize()`·`ValueAlignment()` | 값 블록 크기·정렬(byte) | 0·1 |
| `SupportedOperation()` | 시험 종류 | Basic |
| `InitializeMemory(owner, memory) → Result<void>` | 값을 기본값으로 생성한다(UE InitializeMemory). 실패: 할당 오류 | 아무것도 안 함 |
| `FreeMemory(owner, memory)` | 값을 소멸한다 | 아무것도 안 함 |
| `CopyValues(owner, memory, sourceKey, source) → Result<void>` | source 값을 복사한다. sourceKey는 같은 클래스다 | — |
| `Clear(owner, memory)` | 지운 값으로 둔다(아래 표 — UE는 기본 memzero) | — |
| `IsEmpty(owner, memory)` | 값이 없는지 | — |
| `GetLocation(owner, memory, out)`·`GetRotation(owner, memory, out)` | 위치·회전을 뽑는다 | 거짓 |
| `TestBasicOperation`·`TestArithmeticOperation(op, int32, float)`·`TestTextOperation(op, StringView)` | decorator 시험 | 거짓 |
| `CompareValues(owner, memory, otherKey, other)` | 값 비교(2.1절) | — |
| `DescribeValue(owner, memory, String& out) → Result<void>` | 값 설명을 덧붙인다 | — |
| `DescribeSelf(String& out)`·`DescribeArithmeticParam(int32, float, String& out)` | 설정·시험 인자 설명 | 빈 문자열 |
| `IsAllowedByFilter(const BlackboardKeyFilter&)` | 선택자 허용 종류에 맞는지 | 클래스가 같다 |

종류별 정적 함수: `using DataType`, `static DataType InvalidValue()`, `static DataType GetValue(const K& key, const BlackboardComponent& owner, const uint8* memory)`, `static Result<bool> SetValue(const K& key, BlackboardComponent& owner, uint8* memory, 값) → 바뀌었는지`(UE `TDataClass::GetValue`·`SetValue`).

| 종류 | DataType | 시험 | 설정 필드(Edit) | 기본값 | Clear·IsEmpty | 비교 | 설명 |
|---|---|---|---|---|---|---|---|
| `BlackboardKeyBool` | bool | Basic(값) | `defaultValue` | false | false · !값 | Equal·NotEqual | `true`·`false` |
| `BlackboardKeyInt` | int32 | Arithmetic(int) | `defaultValue` | 0 | 0 · 값 == 0 | 순서 | `%d` |
| `BlackboardKeyFloat` | float | Arithmetic(float, 정확 비교) | `defaultValue` | 0 | 0 · bit가 모두 0(UE memzero 검사 — -0은 비지 않음) | 차 < 1e-4면 Equal, 아니면 순서(UE `KINDA_SMALL_NUMBER`) | `%f` |
| `BlackboardKeyEnum` | uint8 | Arithmetic(int) | `enumType`(TypeId), `defaultValue` | 0 | 0 · 값 == 0 | 순서 | 열거자 이름, enumType 없음이면 `UNKNOWN!` |
| `BlackboardKeyName` | `Name` | Text | `defaultValue` | None | None · IsNone | Equal·NotEqual(Name 같음) | 이름 원문 |
| `BlackboardKeyString` | `String`(component 할당기) | Text | `defaultValue` | 빈 문자열 | 빈 · 빈지 | byte 같음(UE `Equals` 기본 대소문자 구분) | 원문 |
| `BlackboardKeyVector` | `Vec3d` | Basic(유효) | `useDefaultValue`, `defaultValue` | useDefaultValue면 defaultValue, 아니면 무효 | 무효 · !유효 | `Equals(1e-4)` | `X=%.3f Y=%.3f Z=%.3f`, 무효 `(invalid)` |
| `BlackboardKeyRotator` | `Rotator<double>` | Basic(유효) | `useDefaultValue`, `defaultValue` | 같은 규칙 | 무효 · !유효 | `Equals(1e-4)` | `P=%f Y=%f R=%f`, 무효 `(invalid)` |
| `BlackboardKeyObject` | `ObjectHandle`(World) | Basic(살아 있음) | `baseClass`(TypeId, 기본 `Object`) | null(AID4) | null · null | handle 같음 | 객체 이름, 없으면 `None` |
| `BlackboardKeyClass` | `TypeId` | Basic(유효 id) | `baseClass`(기본 `Object`), `defaultValue` | defaultValue | 무효 id · 무효 id | 같음 | 클래스 이름, 없으면 `None` |

- 바뀜 판정(`SetValue`의 bool): 값 비교가 정확히 다를 때다(UE `SetValueInMemory` — `!=`). String은 byte 비교(UE `!Equals`), Object는 handle이 다르거나 생사가 다를 때(UE `SetWeakObjectInMemory`).
- 시험 문자열 비교(Name·String의 Text 시험)는 ASCII 대소문자를 무시한다(UE `FString ==`·`Contains` 기본 `IgnoreCase`). 비ASCII는 byte 비교다(Name 비교 규칙과 같다 — UE는 Unicode 소문자화).
- Object 값 읽기: 저장한 handle의 객체가 죽었으면 null을 돌려준다(UE weak `Get()`). 시험 Set은 살아 있음이다. `IsEmpty`는 handle이 null인지만 본다(UE memzero 검사 — 죽었지만 null 아닌 값은 비지 않음).
- Object 위치·회전: 값이 Actor면 `ActorLocation`·`ActorRotation`(UE `GetActorLocation`·`GetActorRotation`).
- Object·Class 허용: filter의 같은 클래스이고 `baseClass`가 filter의 baseClass와 같거나 그 파생(UE `IsChildOf`). Enum 허용: 같은 클래스이고 `enumType`이 같다.
- Object 값을 쓸 때 baseClass 검사는 하지 않는다(UE도 안 한다).

### 2.3 `BlackboardData`

`BlackboardData`(ROCKS_CLASS, `Asset` 파생 — UE `UBlackboardData : UDataAsset`):

| 필드 | 뜻 |
|---|---|
| `ObjectRef<BlackboardData> parent`(Edit) | 부모 blackboard. 부모 key가 먼저 번호를 받는다 |
| `Array<BlackboardEntry> keys`(Edit) | 이 에셋의 key |

`BlackboardEntry`(ROCKS_STRUCT): `Name entryName`, `ObjectRef<BlackboardKeyType> keyType`(하위 객체), `bool instanceSynced`, EditorOnly `String entryDescription`·`Name entryCategory`.

함수(UE 같은 이름):

- `FirstKeyId()`: 부모의 `NumKeys()`(부모 없으면 0). UE는 `FirstKeyID`를 캐시하고 `UpdateKeyIDs`로 갱신한다. Rocks는 매번 사슬을 걷는다(에셋이 불변이라 캐시가 필요 없다).
- `NumKeys()`: `FirstKeyId() + keys.Size()`.
- `KeyId(Name) → BlackboardKey`: 자기 key 먼저, 없으면 부모(UE `InternalGetKeyID(CheckParentKeys)`). 없으면 `InvalidBlackboardKey`.
- `KeyName(key)`, `Entry(key) → const BlackboardEntry*`, `KeyTypeOf(key) → const BlackboardKeyType*`, `IsKeyInstanceSynced(key)`, `IsValidKey(key)`.
- `HasSynchronizedKeys()`: 부모가 동기 key를 가졌거나 자기 key 중 `instanceSynced`가 있다(UE `UpdateIfHasSynchronizedKeys` 결과 — 캐시 없이 계산).
- `IsValid()`: 사슬이 `MaxBlackboardParentDepth` 안이고 순환이 없고, 자기 key 이름이 부모 사슬에 없고(UE — 중복이면 Error 로그 `Blackboard asset (%s) has duplicated key (%s) in parent chain!`), `NumKeys() <= MaxBlackboardKeys`다. 앞의 두 조건과 key 수 상한은 Rocks가 더한 검사다(Error 로그).
- `IsChildOf(other)`·`IsRelatedTo(other)`(UE 그대로).
- `SelfKeyName = "SelfActor"`(UE `FBlackboard::KeySelf`), `static Result<void> UpdateSelfKey(ObjectRegistry&, access, BlackboardData&)`(AID11 — UE `UpdatePersistentKey<UBlackboardKeyType_Object>(KeySelf)`): 부모가 없고 key가 없으면 `baseClass = Actor`인 Object key를 끝에 더하고, 부모가 있고 자기 key에 있으면 그 항목을 뺀다(부모 사슬이 가진다).

사슬을 걷는 함수는 깊이 상한에서 멈춘다(무효 에셋에서도 끝난다). 무효 에셋의 key 함수 결과는 뜻이 없다 — `BlackboardComponent`가 초기화 때 `IsValid`로 거른다.

### 2.4 `BlackboardComponent`

`BlackboardComponent`(ROCKS_CLASS, `Component` 파생 — UE `UBlackboardComponent`). Tick하지 않는다. 필드는 모두 native다(값 블록·key별 위치·관찰자·대기 통지·동기 등록 여부).

**초기화**

- `InitializeBlackboard(const BlackboardData& asset) → Result<void>`(UE `InitializeBlackboard`): 같은 에셋이면 아무것도 하지 않고 성공이다(모은 값을 지키려고 — UE). 다른 에셋이면 옛 값을 소멸하고(UE는 동기 key가 있을 때만 `DestroyValues`를 부른다 — Rocks는 String을 놓아야 해서 늘 소멸한다) 동기 등록을 푼다. 새 에셋이 `IsValid`가 아니면 Error 로그(`Blackboard asset (%s) has errors and can't be used!`) 뒤 `InvalidArgument`이고 component는 에셋 없음 상태다.
- 값 배치: key 번호마다 key 종류의 크기·정렬을 모아 정렬이 큰 것 먼저(같으면 크기 큰 것, 같으면 번호 순)로 놓는다. UE는 크기 내림차순에 4 byte 맞춤이다(배치는 밖에서 보이지 않는다).
- 값 생성: 번호 순으로 `InitializeMemory`. 실패하면 만든 값을 소멸하고 그 오류다(에셋 없음 상태).
- 에셋 수명(AID2): component는 에셋을 빌린다. 넘긴 쪽이 다음 `InitializeBlackboard`나 component 등록 해제까지 에셋을 상주시킨다(AI1b부터 기본 에셋은 component가 lease를 쥔다).
- 동기 key: 에셋이 `HasSynchronizedKeys`면 `AiSystem`에 등록하고, 같은 에셋을 쓰는 다른 component 중 처음으로 `ShouldSyncWithBlackboard`인 것에서 자기 에셋의 `instanceSynced` key 값을 복사한다(통지 없음 — UE `PopulateSynchronizedKeys`). `AiSystem`이 없으면 Error 로그 뒤 `NotReady`다(AID9).
- `OnRegister`: 주인 Actor의 `BrainComponent`를 찾아 둔다(UE `InitializeComponent`의 `BrainComp` — brain이 blackboard를 캐시하는 쪽은 AI2). `OnUnregister`: 동기 등록을 풀고 값을 소멸한다(UE `UninitializeComponent`).

**읽기·쓰기**(UE 같은 이름, key 번호판과 `Name`판)

- `GetValue<K>(key) → K::DataType`, `SetValue<K>(key, 값) → Result<void>`(AID6). 쓰기는 key 종류가 K가 아니면 `TypeMismatch`, 에셋 없음·key 없음이면 `NotFound`다. 값이 바뀌었으면 그 key 관찰자에 통지하고, 동기 key면 같은 에셋을 쓰고 `ShouldSyncWithBlackboard`인 다른 component에 같은 값을 쓰고 그쪽 관찰자에 통지한다(바뀜 판정 없이 — UE).
- `GetValueAsBool`·`Int`·`Float`·`Enum`·`Name`·`String`(→ `StringView` — 다음 쓰기까지 유효)·`Vector`·`Rotator`·`Object`·`Class`(Name), `SetValueAs*`(Name)(UE 함수 표).
- `IsVectorValueSet(key)`, `GetLocationFromEntry(key, out)`, `GetRotationFromEntry(key, out)`, `IsKeyOfType<K>(key)`.
- `ClearValue(key)`: 값이 비어 있지 않으면 `Clear` 뒤 통지하고, 동기 key면 다른 component에 값을 복사·통지한다(UE).
- `CopyKeyValue(source, destination) → bool`: 두 key 종류의 클래스가 같아야 한다. 통지하지 않는다(UE).
- `CompareKeyValues(keyA, keyB) → BlackboardCompare`: 클래스가 다르면 NotEqual(UE는 호출자가 넘긴 종류로 비교하고 검사하지 않는다).
- `KeyId(Name)`, `KeyName(key)`, `KeyTypeOf(key)`, `NumKeys()`, `IsKeyInstanceSynced(key)`, `HasValidAsset()`, `BlackboardAsset()`, `BrainComponent()`(handle), `IsCompatibleWith(const BlackboardData&)`(UE — 사슬의 에셋이 같거나 key 목록이 같다. key 목록 같음은 이름과 key 클래스가 차례로 같음 — UE `FBlackboardEntry::operator==`).

**관찰자**(UE `RegisterObserver` 계열)

- `BlackboardObserver = Delegate<BlackboardNotificationResult(const BlackboardComponent&, BlackboardKey)>`, `BlackboardObserverHandle`(uint64, 0 = 없음).
- `RegisterObserver(key, const void* owner, BlackboardObserver) → Result<BlackboardObserverHandle>`: 등록 순서대로 통지한다(UE `TMultiMap` 순서는 정해지지 않았다). 같은 delegate 중복 등록은 거르지 않는다(Rocks delegate는 정체성 handle이 없다 — UE는 같은 delegate handle이면 기존 handle을 돌려준다).
- `UnregisterObserver(key, handle)`, `UnregisterObserversFrom(owner)`, `PauseObserverNotifications()`, `ResumeObserverNotifications(sendQueued)`.
- 통지: 멈춤 중이면 key를 대기 목록에 한 번만 넣는다(관찰자가 있을 때만 — UE). 통지 중 해제·`RemoveObserver` 반환은 표시만 하고 가장 바깥 통지가 끝날 때 지운다(UE 재귀 수 규칙). 표시된 관찰자는 그 뒤 통지에서 건너뛴다.

**설명**: `DescribeKeyValue(key, mode, out)`(OnlyValue `값`, KeyWithValue `이름: 값`, 그 밖 `이름 [종류]: 값` — 종류는 클래스 이름에서 `BlackboardKey` 접두를 뗀 것), `DebugInfoString(mode, out)`(UE `GetDebugInfoString` — 머리 줄, 정렬한 key 줄, Full이면 관찰 key 목록 또는 `NONE`).

**동기 판단**: `ShouldSyncWithBlackboard(other)` = other가 자기가 아니고, (자기 brain이 없거나 brain의 AI 주인이 `ShouldSyncBlackboardWith(other)`) 또는 (other의 brain이 없거나 그 AI 주인이 `ShouldSyncBlackboardWith(this)`)다(UE 그대로). AI 주인은 `BrainComponent::AiOwner()`(아래)다.

### 2.5 Gameplay 접점

- `BrainComponent::AiOwner() → ObjectHandle`(UE `GetAIOwner`): 주인 Actor가 `AiController`면 그것, Pawn이면 그 Controller가 `AiController`일 때 그것, 아니면 null이다. UE는 등록 때 캐시한다(`OnRegister`). Rocks는 부를 때 계산한다(Possess 뒤에도 맞다).
- `AiController::ShouldSyncBlackboardWith(const Component& otherBlackboard) const → bool`(virtual, 기본 true — AID10).
- 엔진 런타임 39장에 두 함수를 적는다(39.3절).

### 2.6 key 선택자

`BlackboardKeySelector`(ROCKS_STRUCT — UE `FBlackboardKeySelector`, 노드 속성 — AI2):

- 저장 필드: `Name selectedKeyName`(Edit), `bool noneIsAllowedValue`(Edit).
- 실행 필드(native — 저장 안 함, UE transient): `allowedTypes`(`Array<BlackboardKeyFilter>`), `selectedKeyId`, `selectedKeyType`(key 종류 클래스 TypeId).
- `AddObjectFilter(baseClass)`·`AddClassFilter(baseClass)`·`AddEnumFilter(enumType)`·`AddIntFilter()`·`AddFloatFilter()`·`AddBoolFilter()`·`AddVectorFilter()`·`AddRotatorFilter()`·`AddStringFilter()`·`AddNameFilter()` → `Result<void>`(할당 실패). UE는 filter마다 key 종류 객체를 만든다 — Rocks는 값 struct다.
- `ResolveSelectedKey(const BlackboardData&)`(UE): 이름이 있거나 None이 허용되지 않으면 — 이름이 None이고 None 불허면 먼저 `InitSelection`(사슬의 key를 자식 에셋부터 차례로 보며 허용 종류(목록이 비면 모두)에 맞는 첫 key 이름을 고른다) — 이름으로 번호·종류를 찾는다. 못 찾으면 Warning `Failed to find key '%s' in BB asset %s. BB Key Selector will be set to 'Invalid'`. 허용 종류 검사는 하지 않는다(UE는 편집기 저장 때만 본다).
- `SelectedKeyId()`, `IsSet()`, `IsNone()`(None 허용이고 번호 없음), `NeedsResolving()`(번호 없고 이름 있음), `InvalidateResolvedKey()`, `AllowNoneAsValue(bool)`.

### 2.7 `AiSystem`

`AiSystem`(WorldSubsystem, 이름 "AiSystem" — UE `UAISystem`): Game·Tryout·Preview World에 생긴다(UE는 게임 World에서 `CreateAISystem`). AI1은 동기 blackboard 등록표만 가진다(behavior tree 관리자·perception은 AI2·AI5가 더한다).

- `RegisterBlackboardComponent(const BlackboardData&, ObjectHandle component) → Result<void>`, `UnregisterBlackboardComponent(const BlackboardData&, ObjectHandle)`, `ForEachBlackboardComponent(const BlackboardData&, fn)`(등록 순서). 에셋 하나마다 component 목록이다(에셋 객체 주소가 키 — 같은 에셋 객체를 쓰는 component끼리만 동기한다, UE `BlackboardDataToComponentsMap`). 등록이 남은 채 World가 닫히면 Warning 없이 비운다(component 해제 순서와 무관).

### 2.8 UE와 다른 점

1. key instance 없음(AID3), Object key 기본값 없음·World handle(AID4), Class key TypeId(AID5).
2. 쓰기 `Result<void>`(AID6), NativeEnum 없음(AID7).
3. `BlackboardCompare` NotEqual 분리(2.1절), 부모 사슬 깊이·순환·key 수 검사(2.3절), key 번호 캐시 없음.
4. 에셋을 바꿀 때 늘 옛 값을 소멸한다(2.4절).
5. 관찰자 등록 순서 통지·중복 등록 허용(2.4절).
6. `CompareKeyValues` 클래스 검사(2.4절).
7. Text 시험은 ASCII만 대소문자를 무시한다(2.2절).
8. 동기 key는 `AiSystem`이 있어야 하고, 동기 key 없는 blackboard는 `AiSystem` 없이 동작한다(AID9).
9. SelfActor key는 만드는 쪽이 넣는다(AID11). 게임별 영속 key delegate(UE `OnUpdateKeys`)는 두지 않는다(쓰는 곳이 생길 때).
10. key 선택자 허용 종류가 값 struct다(2.6절).
11. `AiOwner`를 캐시하지 않는다(2.5절).

### 2.9 시험

`Engine/Source/Runtime/Ai/Tests/BlackboardTests.cpp`(EngineTests). 에셋은 패키지 없는 Registry에서 코드로 만들고, World는 Gameplay 시험 fixture처럼 만든다.

| 시험 | 확인 |
|---|---|
| `Blackboard_KeyIdsFollowParentChain` | 부모 key가 먼저 번호를 받고, 자식에서 부모 key를 찾고, 없는 이름은 무효다 |
| `Blackboard_InvalidAssetsRejected` | 부모 사슬 중복 이름·순환·깊이 초과가 `IsValid` 거짓이고 `InitializeBlackboard`가 `InvalidArgument`다 |
| `Blackboard_DefaultsClearAndEmpty` | 종류마다 기본값·Clear 값·IsEmpty(2.2절 표), Vector·Rotator `useDefaultValue` |
| `Blackboard_SetValueResultsAndNotify` | 종류 다름 `TypeMismatch`, 없는 key `NotFound`, 바뀐 값만 통지, 같은 값은 통지 없음 |
| `Blackboard_ObserverRemovalAndPause` | `RemoveObserver` 반환·통지 중 해제·owner 단위 해제, 멈춤 중 대기(한 번)와 재개 통지·버림 |
| `Blackboard_KeyTests` | Basic·Arithmetic·Text 시험(대소문자 무시 포함)과 설명 문자열 |
| `Blackboard_CompareAndCopy` | 순서 있는 비교·NotEqual, 클래스 다른 비교·복사 거부, 복사는 통지 없음 |
| `Blackboard_ObjectValuesFollowWorld` | Actor 위치·회전 뽑기, Actor가 죽으면 읽기 null·시험 NotSet·IsEmpty 거짓 |
| `Blackboard_SyncedKeysPropagate` | 두 번째 component가 초기 값을 복사받고, 쓰기·지우기가 다른 component에 퍼지고 통지되며, `ShouldSyncBlackboardWith` 거짓이면 퍼지지 않고, `AiSystem` 없으면 `NotReady` |
| `Blackboard_ReinitializeDestroysValues` | 같은 에셋 재초기화는 값을 지키고, 다른 에셋은 옛 값을 소멸한다(String 할당 수 균형) |
| `Blackboard_KeySelectorResolves` | 허용 종류로 첫 key 고르기, None 허용, 없는 이름 Warning·무효 |
| `Blackboard_SelfKeyFollowsParent` | 부모 없으면 SelfActor 추가, 부모가 있으면 자기 항목 제거 |
