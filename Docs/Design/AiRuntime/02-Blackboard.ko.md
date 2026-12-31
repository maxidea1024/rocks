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
- `MaxBlackboardParentDepth = 64`: 부모 사슬 에셋 수 상한이다. UE는 상한이 없고 편집기가 순환만 막는다. Rocks는 넘거나 순환하면 사본을 만들지 않는다(2.4절).
- `BlackboardCompare`(Less·Equal·Greater·NotEqual): 값 비교 결과다. UE는 `NotEqual = Greater`(같은 값 1)다. Rocks는 순서 있는 종류(Int·Float·Enum)만 Less·Greater를, 순서 없는 종류는 NotEqual을 돌려준다. `Equal`인지만 보는 UE 호출자(decorator)는 같은 답이다.
- `BlackboardKeyOperation`(Basic·Arithmetic·Text): key 종류가 받는 시험 종류다.
- ROCKS_ENUM(decorator 속성 — AI4): `BasicKeyOperation`(Set·NotSet), `ArithmeticKeyOperation`(Equal·NotEqual·Less·LessOrEqual·Greater·GreaterOrEqual), `TextKeyOperation`(Equal·NotEqual·Contain·NotContain).
- `BlackboardNotificationResult`(RemoveObserver·ContinueObserving), `BlackboardDescription`(OnlyValue·KeyWithValue·DetailedKeyWithValue·Full — UE `EBlackboardDescription`).

### 2.2 key 종류

`BlackboardKeyKind`(ROCKS_ENUM): Bool·Int·Float·Enum·Name·String·Vector·Rotator·Object·Class·Struct(UE `UBlackboardKeyType_*` 클래스 — AID3). Struct는 AI1b다(2.11.1절).

`BlackboardKeyType`(ROCKS_STRUCT — UE key 종류 객체의 설정 필드, 종류에 맞는 필드만 쓴다):

| 필드(Edit) | 종류 | UE |
|---|---|---|
| `kind` | 모두 | key 클래스 |
| `boolDefault` | Bool | `bDefaultValue` |
| `intDefault` | Int | `DefaultValue` |
| `floatDefault` | Float | `DefaultValue` |
| `enumType`(TypeId), `enumDefault`(uint8) | Enum | `EnumType`, `DefaultValue` |
| `nameDefault` | Name | `DefaultValue` |
| `stringDefault` | String | `DefaultValue` |
| `useDefaultValue`, `vectorDefault`, `rotatorDefault` | Vector·Rotator | `bUseDefaultValue`, `DefaultValue` |
| `baseClass`(TypeId, 기본 `Object`) | Object·Class | `BaseClass` |
| `classDefault`(TypeId) | Class | `DefaultValue` |
| `structDefault`(`InstancedStruct<>`) | Struct | `DefaultValue`(`FInstancedStruct`) |

종류별 규칙(UE `BlackboardKeyType_*.cpp`):

| 종류 | 값 | 시험 | 기본값 | Clear · IsEmpty | 비교 | 설명 |
|---|---|---|---|---|---|---|
| Bool | bool | Basic(값) | boolDefault | false · !값 | Equal·NotEqual | `true`·`false` |
| Int | int32 | Arithmetic(int) | intDefault | 0 · 값 == 0 | 순서 | `%d` |
| Float | float | Arithmetic(float, 정확 비교) | floatDefault | 0 · bit가 모두 0(UE memzero 검사 — -0은 비지 않음) | 차 < 1e-4면 Equal, 아니면 순서(UE `KINDA_SMALL_NUMBER`) | `%f` |
| Enum | uint8 | Arithmetic(int) | enumDefault | 0 · 값 == 0 | 순서 | 열거자 이름, 없으면 `UNKNOWN!` |
| Name | `Name` | Text | nameDefault | None · IsNone | Equal·NotEqual(Name 같음) | 이름 원문 |
| String | `String`(component 할당기) | Text | stringDefault | 빈 · 빈지 | byte 같음(UE `Equals` 기본 대소문자 구분) | 원문 |
| Vector | `Vec3d` | Basic(유효) | useDefaultValue면 vectorDefault, 아니면 무효 | 무효 · !유효 | `Equals(1e-4)` | `X=%.3f Y=%.3f Z=%.3f`, 무효 `(invalid)` |
| Rotator | `Rotator<double>` | Basic(유효) | 같은 규칙(rotatorDefault) | 무효 · !유효 | `Equals(1e-4)` | `P=%f Y=%f R=%f`, 무효 `(invalid)` |
| Object | `ObjectHandle`(World) | Basic(살아 있음) | null(AID4) | null · null | handle 같음 | 객체 이름, 없으면 `None` |
| Class | `TypeId` | Basic(유효 id) | classDefault | 무효 id · 무효 id | 같음 | 클래스 이름, 없으면 `None` |
| Struct | 담긴 struct 값(제자리, component 할당기) | Basic(기본값과 다름) | structDefault 사본 | structDefault 사본 · struct 기본 생성 값과 같음 | 같은 형식이고 Record byte 같음이면 Equal, 아니면 NotEqual | `(멤버=값,…)`, 빈 key `None`(2.11.1절) |

- 바뀜 판정(쓰기가 통지하는가): 값이 정확히 다를 때다(UE `SetValueInMemory` — `!=`). String은 byte 비교(UE `!Equals`), Object는 handle이 다르거나 생사가 다를 때(UE `SetWeakObjectInMemory`).
- Text 시험(Name·String)은 ASCII 대소문자를 무시한다(UE `FString ==`·`Contains` 기본 `IgnoreCase`). 비ASCII는 byte 비교다(Name 비교 규칙과 같다 — UE는 Unicode 소문자화).
- Object 값 읽기: 저장한 handle의 객체가 죽었으면 null을 돌려준다(UE weak `Get()`). 시험 Set은 살아 있음이다. `IsEmpty`는 handle이 null인지만 본다(UE memzero 검사 — 죽었지만 null 아닌 값은 비지 않음).
- 위치·회전 뽑기(UE `GetLocation`·`GetRotation`): Vector·Rotator는 유효할 때 그 값, Object는 값이 살아 있는 Actor면 `ActorLocation`·`ActorRotation`, 나머지는 거짓.
- Object 값을 쓸 때 baseClass 검사는 하지 않는다(UE도 안 한다).
- 설명 함수(UE `DescribeSelf`): Object·Class는 baseClass 이름(0이면 `Object`), Enum은 enumType 이름, 그 밖은 빈 문자열. 시험 인자 설명(UE `DescribeArithmeticParam`): Int `%d`, Float `%f`, Enum 열거자 이름.
- 설명의 이름 규칙(개정 3): 타입 이름은 리플렉션 이름의 마지막 `::` 뒤다(UE `GetNameSafe(Class)`처럼 `Pawn`). Enum 값은 열거자 표시 이름(없으면 C++ 이름)이고, enumType이 없거나 그 값의 열거자가 없으면 `UNKNOWN!`다. Object 값은 객체 이름이고, 이름 없는 객체는 타입 이름이다. Name 원문을 읽을 수 없는 토큰은 `(unknown name)`이다.

### 2.3 `BlackboardData`

`BlackboardData`(ROCKS_CLASS, `Asset` 파생 — UE `UBlackboardData : UDataAsset`):

| 필드 | 뜻 |
|---|---|
| `ObjectRef<BlackboardData> parent`(Edit) | 부모 blackboard. 부모 사슬 key가 먼저 번호를 받는다 |
| `Array<BlackboardEntry> keys`(Edit) | 이 에셋의 key |

`BlackboardEntry`(ROCKS_STRUCT): `Name entryName`, `BlackboardKeyType keyType`, `bool instanceSynced`, EditorOnly `String entryDescription`·`Name entryCategory`.

- `SelfKeyName = "SelfActor"`(UE `FBlackboard::KeySelf`).
- `UpdateSelfKey(Name selfKey) → Result<void>`(AID11 — UE `UpdatePersistentKey<UBlackboardKeyType_Object>(KeySelf)`, 쓰기 Borrow 안에서 부른다): 부모가 없고 그 이름의 key가 없으면 `kind = Object`, `baseClass = Actor`인 항목을 끝에 더하고, 부모가 있고 자기 key에 있으면 그 항목을 뺀다(부모 사슬이 가진다). selfKey는 엔진 이름 pool에 넣은 `SelfKeyName`이다.
- key 번호·이름 찾기는 실행 사본(2.4절)이 한다. 에셋 객체 함수가 부모를 따라가려면 Registry가 필요해서다(UE `GetKeyID`·`GetNumKeys`·`FirstKeyID`).

### 2.4 `BlackboardLayout`

`BlackboardLayout`(native, 불변 — AID2): 에셋과 부모 사슬을 편 key 표다. 같은 에셋으로 초기화하는 component들이 `SharedPtr<const BlackboardLayout>`로 나눈다.

- 만들기: `BuildBlackboardLayout(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle blackboard, Allocator&) → Result<SharedPtr<const BlackboardLayout>>`. 에셋과 부모를 차례로 빌려(`Resolve`) 사슬을 모으고, 부모 사슬 key가 먼저 번호를 받게 뿌리부터 key를 복사한다(UE `FirstKeyID = Parent->GetNumKeys()`).
- 오류(사본을 만들지 않는다 — Error 로그 `Blackboard asset (%s) has errors and can't be used!` 앞에 원인 로그): 사슬 순환·깊이 초과 `InvalidArgument`(Rocks 검사 — UE는 편집기가 순환을 막는다), 사슬 에셋 하나의 key 이름이 그 부모 사슬에 있음 `InvalidArgument`(UE `IsValid` — `Blackboard asset (%s) has duplicated key (%s) in parent chain!`. UE는 초기화하는 에셋만 보고 Rocks는 사슬의 모든 에셋을 본다), key 수 > `MaxBlackboardKeys` `InvalidArgument`, Struct key의 struct를 복사할 수 없음 `Unsupported`(2.11.1절), 없는 객체·Borrow 실패는 그 오류, 할당 실패.
- 함수(UE `UBlackboardData` 같은 이름): `NumKeys()`, `KeyId(Name)`(자식 에셋 key부터 사슬을 따라 — UE `InternalGetKeyID(CheckParentKeys)`, 없으면 무효), `KeyName(key)`, `KeyType(key) → const BlackboardKeyType*`, `IsKeyInstanceSynced(key)`, `HasSynchronizedKeys()`(UE `bHasSynchronizedKeys`), `IsValidKey(key)`, `Asset()`(자식 에셋 handle), `ChainLength()`·`ChainAsset(index)`(자식부터)·`ChainFirstKey(index)`·`ChainKeyCount(index)`(UE `FirstKeyID`·`Keys.Num()`), `Key(key)`(key 사본), `Names()`(에셋 Registry 이름 pool — key 이름 글자), `AssetName()`(만들 때의 에셋 이름 — 설명·로그), `IsChildOf(ObjectHandle)`·`IsRelatedTo(const BlackboardLayout&)`(UE — 사슬의 handle로), `ValueBytes()`(값 블록 크기)·`ValueOffset(key)`.
- 값 배치: key마다 종류의 크기·정렬을 모아 정렬이 큰 것 먼저(같으면 크기 큰 것, 같으면 번호 순)로 놓는다. UE는 크기 내림차순에 4 byte 맞춤이다(배치는 밖에서 보이지 않는다).
- 사본은 에셋 객체를 가리키지 않는다. 같은 에셋인지는 `Asset()` handle로 본다(handle은 세대가 있어 다시 로드하면 다르다).

### 2.5 `BlackboardComponent`

`BlackboardComponent`(ROCKS_CLASS, `Component` 파생 — UE `UBlackboardComponent`). Tick하지 않는다. 필드는 모두 native다(사본, 값 블록, 관찰자, 대기 통지, 동기 등록 여부, brain handle).

**초기화**

- `InitializeBlackboard(SharedPtr<const BlackboardLayout>) → Result<void>`(UE `InitializeBlackboard`): null이면 `InvalidArgument`. 같은 에셋(`Asset()` handle)이면 아무것도 하지 않고 성공이다(모은 값을 지키려고 — UE). 다른 에셋이면 동기 등록을 풀고 옛 값을 소멸한다(UE는 동기 key가 있을 때만 `DestroyValues`를 부른다 — Rocks는 String을 놓아야 해서 늘 소멸한다).
- 값 생성: 번호 순으로 기본값을 만든다. 실패하면 만든 값을 소멸하고 그 오류다(에셋 없음 상태).
- 동기 key: 사본이 `HasSynchronizedKeys`면 `AiSystem`에 등록하고, 같은 에셋 사슬에 등록된 다른 component(2.8절 순서) 중 처음으로 `ShouldSyncWithBlackboard`인 것에서 자기 에셋(사슬의 자식) key 중 `instanceSynced`인 것의 값을 복사한다(부모 에셋 key는 복사하지 않는다 — UE `PopulateSynchronizedKeys`의 `BlackboardAsset->Keys`. 통지 없음). 상대에 같은 이름·종류 key가 없으면 건너뛴다. `AiSystem`이 없으면 Error 로그 뒤 `NotReady`(값을 소멸하고 에셋 없음 상태 — AID9).
- 기본 에셋(`defaultBlackboardAsset`)은 등록 때 로드해 넣는다(2.11.2절).
- `OnRegister`: 주인 Actor의 `BrainComponent`를 찾아 둔다(UE `InitializeComponent`의 `BrainComp` — brain이 blackboard를 캐시하는 쪽은 AI2). brain이 나중에 붙으면 `CacheBrainComponent(handle)`(UE 같은 이름)로 지정한다. 지정한 brain은 `Brain()`이다. `OnUnregister`: 동기 등록을 풀고 값을 소멸한다(UE `UninitializeComponent`).

**읽기·쓰기**(UE 같은 이름, key 번호판과 `Name`판)

- `GetValueAsBool`·`Int`·`Float`·`Enum`·`Name`·`String`(→ `StringView` — 다음 쓰기·지우기·재초기화까지 유효)·`Vector`·`Rotator`·`Object`·`Class`: 에셋 없음·key 없음·종류 다름이면 그 종류의 무효 값(UE `InvalidValue` — false·0·None·빈 문자열·`AiInvalidLocation`·`AiInvalidRotation`·null·무효 id).
- `SetValueAsBool`… `→ Result<void>`(AID6): 종류 다름 `TypeMismatch`, 에셋 없음·key 없음 `NotFound`, 할당 실패 그 오류. 값이 바뀌었으면 그 key 관찰자에 통지하고, 동기 key면 같은 에셋 사슬을 쓰고 `ShouldSyncWithBlackboard`인 다른 component에 같은 이름 key가 있으면 같은 값을 쓰고 그쪽 관찰자에 통지한다(바뀜 판정 없이 — UE). 그쪽 key 종류가 다르면 Warning 뒤 건너뛴다(UE `check`). 그쪽 String 할당 실패는 Error 로그 뒤 그 오류다(자기 값은 이미 바뀌었다). 이때 `AiSystem`이 없으면 Error 뒤 `NotReady`다.
- `IsVectorValueSet(key)`, `GetLocationFromEntry(key, out) → bool`, `GetRotationFromEntry(key, out) → bool`, `IsKeyOfKind(key, kind)`(UE `IsKeyOfType<T>`).
- `ClearValue(key)`(반환 없음 — UE `void`): 값이 비어 있지 않으면 지운 뒤 통지하고, 동기 key면 지운 자기 값을 다른 component에 복사하고 통지한다(UE `CopyValues` — 상대 규칙으로 지우지 않으므로 Struct `structDefault`가 달라도 쓰는 쪽 기본값이 된다, 2.12절).
- 시험(UE `UBlackboardKeyType::Wrapped*Operation`): `TestBasicOperation(key, op)`, `TestArithmeticOperation(key, op, intValue, floatValue)`, `TestTextOperation(key, op, text)` — key가 없거나 종류가 그 시험 종류가 아니면 거짓. `KeyTestOperation(key)`(UE `GetTestOperation`), `DescribeArithmeticParam(key, intValue, floatValue, out)`.
- `CopyKeyValue(source, destination) → Result<bool>`: 두 key 종류가 같아야 한다(아니면 false). 통지하지 않는다(UE).
- `CompareKeyValues(keyA, keyB) → BlackboardCompare`: 종류가 다르면 NotEqual(UE는 호출자가 넘긴 종류로 비교하고 검사하지 않는다).
- `KeyId(Name)`, `KeyName(key)`, `KeyType(key)`, `NumKeys()`, `IsKeyInstanceSynced(key)`, `HasValidAsset()`, `Layout()`, `Brain()`(brain handle — 이름이 `BrainComponent` 클래스와 겹치지 않게), `IsCompatibleWith(const BlackboardLayout&)`(UE — 내 사슬에 그 에셋이 있거나, 내 사슬 에셋 하나의 key 목록이 그 에셋의 key 목록과 같다. 같음은 이름과 종류가 차례로 같음 — UE `FBlackboardEntry::operator==`).

**관찰자**(UE `RegisterObserver` 계열)

- `BlackboardObserver = Delegate<BlackboardNotificationResult(const BlackboardComponent&, BlackboardKey)>`, `BlackboardObserverHandle`(uint64, 0 = 없음).
- `RegisterObserver(key, const void* owner, BlackboardObserver) → Result<BlackboardObserverHandle>`: 등록 순서대로 통지한다(UE `TMultiMap` 순서는 정해지지 않았다). 오류: 에셋 없음·key 없음 `NotFound`(UE는 검사하지 않는다), 빈 delegate `InvalidArgument`, 할당 실패. 같은 delegate 중복 등록을 거르지 않는다(Rocks delegate는 정체성 handle이 없다 — UE는 같은 delegate handle이면 기존 handle을 돌려준다).
- `UnregisterObserver(key, handle)`, `UnregisterObserversFrom(owner)`, `PauseObserverNotifications()`, `ResumeObserverNotifications(sendQueued)`.
- 통지: 멈춤 중이면 key를 대기 목록에 한 번만 넣는다(그 key 관찰자가 있을 때만 — UE). 통지 중 해제·`RemoveObserver` 반환은 표시만 하고 가장 바깥 통지가 끝날 때 지운다(UE 재귀 수 규칙). 표시된 관찰자는 그 뒤 통지에서 건너뛴다. 통지 중 등록한 관찰자는 그 통지에서 부르지 않는다(시작 때 수까지만 — UE는 정하지 않았다). 약한 대상이 사라진 관찰자는 등록을 푼다.

**설명**: `DescribeKeyValue(key, mode, String& out)`(OnlyValue `값`, KeyWithValue `이름: 값`, 그 밖 `이름 [종류]: 값` — 종류는 `BlackboardKeyKind` 이름), `DebugInfoString(mode, String& out)`(UE `GetDebugInfoString` — 머리 줄 `Blackboard (asset: %s)`, 정렬한 key 줄, Full이면 관찰 key 목록 또는 `NONE`).

**동기 판단**: `ShouldSyncWithBlackboard(other)` = other가 자기가 아니고, (자기 brain이 없거나 brain의 AI 주인이 있고 `ShouldSyncBlackboardWith(other)`) 또는 (other의 brain이 없거나 그 AI 주인이 있고 `ShouldSyncBlackboardWith(this)`)다(UE 그대로). AI 주인은 `BrainComponent::AiOwner()`(2.6절)다.

### 2.6 Gameplay 접점

- `BrainComponent::AiOwner() → ObjectHandle`(UE `GetAIOwner`): 주인 Actor가 `AiController`면 그것, Pawn이면 그 Controller가 `AiController`일 때 그것, 아니면 null이다. UE는 등록 때 캐시한다(`OnRegister`). Rocks는 부를 때 계산한다(Possess 뒤에도 맞다).
- `AiController::ShouldSyncBlackboardWith(const AiBlackboardBase& otherBlackboard) const → bool`(virtual — AID10). 기본은 UE(`AIController.cpp:1153`)처럼 자기 blackboard(`SetBlackboard`로 지정)와 상대가 모두 에셋이 있고 관련됐을 때만 참이다. 관련은 UE `UBlackboardData::IsRelatedTo`(같은 에셋, 한쪽이 다른 쪽 부모 사슬, 부모끼리 관련 — 공통 부모를 둔 형제도 관련)다. Gameplay는 layout을 모르므로 `AiBlackboardBase`의 virtual `IsRelatedToLayout(const BlackboardLayout&)`·`IsBlackboardRelatedTo(const AiBlackboardBase&)`(기본 거짓)로 묻고 `BlackboardComponent`가 덮는다(개정 31).
- 엔진 런타임 39.3절에 두 함수를 적었다.

### 2.7 key 선택자

`BlackboardKeySelector`(ROCKS_STRUCT — UE `FBlackboardKeySelector`, 노드 속성 — AI2):

- 저장 필드: `Name selectedKeyName`(Edit), `bool noneIsAllowedValue`(Edit).
- 실행 필드(native — 저장 안 함, UE transient): `allowedTypes`(`Array<BlackboardKeyFilter>`), `selectedKeyId`, `selectedKeyKind`.
- `BlackboardKeyFilter`(native struct): `kind`, `baseClass`(Object·Class), `enumType`(Enum), `structType`(Struct — 2.11.1절). 허용 판단(UE `IsAllowedByFilter`): 종류가 같고, Object·Class는 key의 baseClass가 filter의 baseClass와 같거나 그 파생(UE `IsChildOf`), Enum은 enumType이 같다.
- `AddObjectFilter(baseClass)`·`AddClassFilter(baseClass)`·`AddEnumFilter(enumType)`·`AddIntFilter()`·`AddFloatFilter()`·`AddBoolFilter()`·`AddVectorFilter()`·`AddRotatorFilter()`·`AddStringFilter()`·`AddNameFilter()`·`AddStructFilter(structType)` → `Result<void>`(할당 실패). UE는 filter마다 key 종류 객체를 만든다.
- `ResolveSelectedKey(const BlackboardLayout&, TypeRegistry&) → bool`(UE — 번호를 찾았거나 None이 허용되면 참): 이름이 있거나 None이 허용되지 않으면 — 이름이 None이고 None 불허면 먼저 `InitSelection`(사슬을 자식 에셋부터 돌며 에셋마다 허용 종류(목록이 비면 모두)에 맞는 첫 key 이름을 고른다. UE는 안쪽 반복만 끊으므로 부모 쪽 에셋의 것이 앞의 것을 덮는다 — 그대로 따른다) — 이름으로 번호·종류를 찾는다. 못 찾으면 Warning `Failed to find key '%s' in BB asset %s. BB Key Selector will be set to 'Invalid'`. 허용 종류 검사는 하지 않는다(UE는 편집기 저장 때만 본다). TypeRegistry는 baseClass 파생 판단에 쓴다.
- `SelectedKeyId()`, `SelectedKeyKind()`, `IsSet()`, `IsNone()`(None 허용이고 번호 없음), `NeedsResolving()`(번호 없고 이름 있음), `InvalidateResolvedKey()`, `AllowNoneAsValue(bool)`, `TryCopyFrom(other)`(허용 종류 목록 복사 — 할당 실패면 그대로).

### 2.8 `AiSystem`

`AiSystem`(WorldSubsystem, 이름 "AiSystem" — UE `UAISystem`): Game·Tryout·Preview World에 생긴다(UE는 게임 World에서 `CreateAISystem`). 개정 80부터 편집 World에도 생긴다(16.1절). 맵이 AI를 끄면(`WorldSettings::enableAiSystem`) Subsystem은 있어도 AI를 새로 시작하지 않는다([WorldSettings 3.5절](../WorldSettings/03-Fields.ko.md)). AI1은 동기 blackboard 등록표만 가진다(behavior tree 관리자·perception은 AI2·AI5가 더한다).

- `RegisterBlackboardComponent(const BlackboardLayout&, ObjectHandle component) → Result<void>`: 사슬의 모든 에셋 밑에 등록한다(UE는 부모마다 재귀 등록). 할당 실패면 이번에 더한 쌍을 되돌린다. `UnregisterBlackboardComponent(const BlackboardLayout&, ObjectHandle component)`: 사슬의 모든 에셋 밑 등록을 푼다.
- `ForEachBlackboardComponent(const BlackboardLayout&, fn)`: 사슬 에셋(자식부터) 밑에 등록된 component를 에셋마다 등록 순서로 준다(UE `FBlackboardDataToComponentsIterator`). 같은 component는 처음 한 번만 준다(UE는 자식·부모 밑에 다 등록된 component를 두 번 준다 — 2.9절). 그래서 부모 에셋을 쓰는 component와 자식 에셋을 쓰는 component가 부모 key를 나눈다.
- `BlackboardComponentCount(ObjectHandle asset)`(진단·시험). World가 닫힐 때 남은 등록은 그냥 비운다.

### 2.9 UE와 다른 점

1. 실행 사본(AID2)과 key 종류 닫힌 집합(AID3) — 사용자 key 종류·key instance 없음. Object key 기본값 없음·World handle(AID4), Class key TypeId(AID5).
2. 쓰기 `Result<void>`(AID6), NativeEnum 없음(AID7).
3. `BlackboardCompare` NotEqual 분리(2.1절), 부모 사슬 깊이·순환·key 수 검사(2.4절).
4. 에셋을 바꿀 때 늘 옛 값을 소멸한다(2.5절).
5. 관찰자 등록 순서 통지·중복 등록 허용(2.5절).
6. `CompareKeyValues` 종류 검사(2.5절).
7. Text 시험은 ASCII만 대소문자를 무시한다(2.2절).
8. 동기 key는 `AiSystem`이 있어야 하고, 동기 key 없는 blackboard는 `AiSystem` 없이 동작한다(AID9).
9. SelfActor key는 만드는 쪽이 넣는다(AID11). 게임별 영속 key delegate(UE `OnUpdateKeys`)는 두지 않는다(쓰는 곳이 생길 때).
10. key 선택자 허용 종류가 값 struct다(2.7절).
11. `AiOwner`를 캐시하지 않는다(2.6절).
12. 부모 사슬 중복 key 검사를 사슬의 모든 에셋에 한다(UE는 초기화하는 에셋만 — 2.4절).
13. 동기 대상 순회에서 같은 component를 한 번만 준다(UE는 자식·부모 등록마다 — 같은 값을 두 번 쓰고 두 번 통지한다, 2.8절).
14. 관찰자 등록에 key 검사(`NotFound`)·빈 delegate 검사가 있고, 통지 중 등록한 관찰자는 그 통지에서 부르지 않는다(2.5절).
15. 동기 key의 종류가 상대 에셋에서 다르면 Warning 뒤 건너뛴다(UE `check` — 2.5절).
16. Struct 값 같음은 Record byte 같음이라 weak 참조 멤버를 보지 않는다(UE `CompareScriptStruct`는 멤버마다 비교 — 2.11.1절).
17. Struct key의 IsEmpty는 struct 기본 생성 값과 같음이다(UE는 값 메모리 0 검사 — 2.11.1절).
18. 기본 blackboard 에셋은 soft 참조이고 등록 때 비동기로 로드한다. 로드가 끝날 때까지 Actor 시작을 미룬다(UE 하드 참조 — 2.11.2절).

### 2.10 시험

`Engine/Source/Runtime/Ai/Tests/BlackboardTests.cpp`(EngineTests). 에셋은 패키지 없는 Registry에서 코드로 만들고, World는 Gameplay 시험 fixture처럼 만든다. 패키지 왕복과 기본 에셋 로드(AI1b)는 `BlackboardAssetTests.cpp`다 — 에셋 시험 환경(`asset_test::AssetEnv`)과 메모리 io·매니페스트 위 AssetManager(입력 에셋 장면과 같은 방식)를 쓰고, struct 형식은 에셋 시험 fixture의 `ComboPoint`다.

| 시험 | 확인 |
|---|---|
| `Blackboard_KeyIdsFollowParentChain` | 부모 key가 먼저 번호를 받고, 자식에서 부모 key를 찾고, 없는 이름은 무효다 |
| `Blackboard_InvalidAssetsRejected` | 부모 사슬 중복 이름·순환·깊이 초과가 사본 만들기 오류다 |
| `Blackboard_DefaultsClearAndEmpty` | 종류마다 기본값·Clear 값·IsEmpty(2.2절 표), Vector·Rotator `useDefaultValue` |
| `Blackboard_SetValueResultsAndNotify` | 종류 다름 `TypeMismatch`, 없는 key `NotFound`, 바뀐 값만 통지, 같은 값은 통지 없음 |
| `Blackboard_ObserverRemovalAndPause` | `RemoveObserver` 반환·통지 중 해제·owner 단위 해제, 멈춤 중 대기(한 번)와 재개 통지·버림 |
| `Blackboard_KeyTests` | Basic·Arithmetic·Text 시험(대소문자 무시 포함)과 설명 문자열 |
| `Blackboard_CompareAndCopy` | 순서 있는 비교·NotEqual, 종류 다른 비교·복사 거부, 복사는 통지 없음 |
| `Blackboard_ObjectValuesFollowWorld` | Actor 위치·회전 뽑기, Actor가 죽으면 읽기 null·시험 NotSet·IsEmpty 거짓 |
| `Blackboard_SyncedKeysPropagate` | 두 번째 component가 초기 값을 복사받고, 쓰기·지우기가 다른 component에 퍼지고 통지되며, `ShouldSyncBlackboardWith` 거짓이면 퍼지지 않고, `AiSystem` 없으면 `NotReady` |
| `Blackboard_ControllerSyncNeedsRelatedAssets` | 기본 동기 판단: blackboard를 지정한 controller의 형제 에셋끼리 부모 동기 key를 나누고, 지정하지 않은 controller 둘은 나누지 않으며, 한쪽이 허락하면 퍼진다(OR) |
| `Blackboard_ReinitializeDestroysValues` | 같은 에셋 재초기화는 값을 지키고, 다른 에셋은 옛 값을 소멸한다 |
| `Blackboard_KeySelectorResolves` | 허용 종류로 첫 key 고르기(파생 baseClass 포함), None 허용, 없는 이름 Warning·무효 |
| `Blackboard_SelfKeyFollowsParent` | 부모 없으면 SelfActor 추가, 부모가 있으면 자기 항목 제거 |
| `Blackboard_StructKeys` | Struct key 기본값·쓰기 형식 검사(`TypeMismatch`)·같은 값도 통지·읽기·지우기·IsEmpty·시험·비교·복사·설명, 빈 key, struct filter, 동기 전파 |
| `BlackboardAsset_PackageRoundTrip` | 에디터 패키지 왕복(모든 key 필드·Struct 기본값·EditorOnly·부모 Hard 의존·재저장 byte), 쿠킹 패키지에 EditorOnly 없음, 로드한 에셋의 사본 |
| `BlackboardAsset_DefaultAssetLoads` | 등록 요청, 대기 중 Actor 시작 안 함, 통지 뒤 사본(부모 사슬 key)과 시작, 두 component의 사본 공유 |
| `BlackboardAsset_DefaultAssetEdgeCases` | 등록 전 초기화면 요청 안 함(Info), 대기 중 초기화면 늦은 사본 무시, 없는 id·하위 경로 Warning과 대기 없음, 해제 뒤 통지 무동작 |

### 2.11 AI1b: Struct key·기본 에셋 로드·패키지 왕복

#### 2.11.1 Struct key

UE `UBlackboardKeyType_Struct`: `FInstancedStruct DefaultValue`가 struct 형식과 기본값을 정한다. 담긴 struct에 강한 참조가 있으면 key instance(`Value`)에, 없으면 값 블록에 raw 값(`ValueSize = struct 크기`, `CopyScriptStruct`·`CompareScriptStruct`)으로 둔다. 시험은 Basic이다.

- `BlackboardKeyType::structDefault`(ROCKS_PROPERTY Edit, `InstancedStruct<>`): 담긴 struct가 key의 struct 형식이고 그 값이 기본값이다. 비어 있으면 struct 없는 key다(UE `GetScriptStruct() == nullptr`): 값 크기 0, 쓰기는 늘 `TypeMismatch`, 읽기는 null, 시험은 NotSet, 설명은 `None`.
- Rocks `InstancedStruct`는 강한 참조를 담지 못한다(담기 조건). 그래서 UE key instance 경로가 없고 값은 늘 값 블록 제자리다(AID3).
- 배치: 값 크기·정렬은 struct의 `RuntimeStructOps`(size·alignment)다.
- 사본: key 설정을 사본에 복사할 때 `structDefault`는 `TryClone`(사본 할당기)이다. 담긴 struct에 copy 연산이 없으면(`RuntimeStructOps::copy` null — 복사 의미가 없는 NATIVE 멤버) 사본 만들기 오류 `Unsupported`다(원인 로그 `Blackboard asset ({Asset}) key ({Key}) holds struct ({Struct}) that can't be copied`).
- 값 생성: struct 기본 생성(construct, component 할당기) 뒤 `structDefault`를 copy한다(UE `InitializeMemory` = `SetValue(DefaultValue)`). 실패면 만든 값을 소멸하고 그 오류다. 소멸은 struct destroy다.
- 쓰기: `SetValueAsStruct(key, TypeId structType, const void* value) → Result<void>`와 Name판, 형식 판 `SetValueAsStruct<S>(key, const S&)`(`GeneratedType<S>::Id()`). struct 형식이 key의 형식과 다르면(빈 key 포함) `TypeMismatch`(UE `SetValue` false), null value `InvalidArgument`, copy 실패는 그 오류다(copy는 실패하면 대상을 바꾸지 않는다). 바뀜 판정은 하지 않는다 — 늘 바뀜으로 통지하고 동기 key면 퍼뜨린다(UE Struct `SetValue`는 같은 struct면 늘 true).
- 읽기: `GetValueAsStruct(key, TypeId structType) → const void*`와 Name판, 형식 판 `GetValueAsStruct<S>(key) → const S*`. 에셋·key 없음·종류 다름·형식 다름이면 null(UE `InvalidValue` 빈 view). 포인터는 그 key의 다음 쓰기·지우기·재초기화까지 유효하다. `KeyStructType(key) → TypeId`: Struct key의 struct 형식(빈 key·다른 종류는 0).
- 지우기: 값을 `structDefault`로 되돌린다(UE `Clear` = `InitializeMemory`). copy 실패(할당)는 Error 로그 뒤 값 그대로다(`ClearValue`는 반환이 없다 — 2.5절).
- 같음: 두 값의 독립 struct Record byte(`SaveStructRecord` — World Registry 문맥)가 같은지다. ChangeNotification CN-D15(생성 setter의 같음)와 같은 "인코딩 byte 같음" 판정이다. weak 참조 멤버는 Record가 null로 쓰므로 같음에서 보지 않는다(2.9절 16). 인코딩 실패(World 없음·할당)는 Error 로그 뒤 다름이다.
- IsEmpty: 값이 struct 기본 생성 값과 같다(위 같음). UE는 값 메모리가 모두 0인지 본다 — Rocks struct는 할당 멤버(String 등)가 있어 byte 검사는 뜻이 없다(2.9절 17). 빈 key는 참이다.
- 비교 `CompareKeyValues`: 두 key가 같은 struct 형식이고 값이 같으면 Equal, 아니면 NotEqual(UE `CompareScriptStruct`).
- 복사 `CopyKeyValue`: 같은 struct 형식이어야 한다(아니면 false — UE는 아무것도 하지 않는다). copy 실패는 그 오류다.
- 시험: Basic — Set은 값이 `structDefault`와 다름이다(UE `!CompareScriptStruct(Memory, DefaultValue)`). 빈 key는 NotSet이다.
- 설명: 값을 리플렉션 텍스트 줄(`ExportLines` — `AssignmentTarget::Value`)로 써서 줄을 쉼표로 이어 괄호로 싼다 — `(x=3,label=abc)`(UE `ExportText`의 `(X=1.000000,Y=2.000000)` 모양). 줄로 쓸 수 없는 값(resolver 없는 non-null weak 참조 등)은 struct 이름 뒤 ` (not describable: {Error})`다. 빈 key는 `None`이다. `DescribeSelf`는 struct 이름(UE `GetNameSafe(ScriptStruct)`)이다.
- key 선택자: `BlackboardKeyFilter::structType`, `AddStructFilter(TypeId)`(UE `AddStructFilter`). 허용은 종류 Struct이고 struct 형식이 같을 때다(UE도 같은 ScriptStruct만 — 파생은 받지 않는다).
- 동기 key: 상대 key의 struct 형식이 다르면 종류 다름과 같이 Warning 뒤 건너뛴다(2.5절).
- 의존: `Ai`의 private 의존에 `ObjectSerialization`(Record)·`ReflectionText`(설명)를 더한다.

#### 2.11.2 기본 blackboard 에셋 로드

UE `UBlackboardComponent::DefaultBlackboardAsset`(EditDefaultsOnly, 하드 참조): 레벨과 함께 로드되고, `InitializeComponent`가 `BlackboardAsset`이 없으면 `InitializeBlackboard(*DefaultBlackboardAsset)`을 부른다. 이미 있으면 Log `InitializeComponent called while BlackboardAsset is not null …`을 남기고 무시한다.

- 필드 `SoftObjectRef<BlackboardData> defaultBlackboardAsset`(ROCKS_PROPERTY Edit, Category "AI" — World → 에셋은 soft, ERD60). `DefaultBlackboardAsset()`, `SetDefaultBlackboardAsset(ref) → Result<void>`(할당 실패). 바꾼 값은 다음 등록에서 쓴다(UE도 초기화 때 한 번 읽는다).
- 등록(`OnRegister`): 사본이 없고 기본 에셋이 null이 아니면 `ComponentAssetLoader::Request(handle, ComponentBlackboardAssetSlot, asset, BlackboardData 형식, 통지 함수)`다(EngineRuntime [33장](../EngineRuntime/33-ComponentAssetLoad.ko.md)). 사본이 이미 있으면(등록 전 `InitializeBlackboard`) 요청하지 않고 Info `InitializeComponent called while BlackboardAsset is not null (set to {Current}). Assuming it's been set via InitializeBlackboard prior to RegisterComponent call. Ignoring DefaultBlackboardAsset {Default}`다(UE 문구 — Log 수준).
- slot: EngineAssets `ComponentAssetSlots.h`에 `ComponentBlackboardAssetSlot = 4`를 더한다(33.4절 표).
- 33.4절 규칙을 따른다: 하위 객체 경로 Warning(요청 안 함), loader 없음·묶인 manager 없음 Warning(프로세스에서 처음 한 번), 요청 실패 Warning(매번) — 모두 대기 없음이다.
- 준비 통지: 실패면 Warning `Blackboard {Asset} failed to load: {Error}`다(사본 없이 둔다 — UE의 null 기본 에셋). 성공이면 같은 에셋 객체의 공유 값(`BlackboardLayoutShared` — 33.5절 ERD81)을 찾고, 없으면 에셋 범위(`manager->With`)에서 `BuildBlackboardLayout(manager Registry, …, ready.allocator)`로 만들어 넣는다. 넣기 실패는 Warning 뒤 만든 사본을 쓴다. 사본 만들기 오류는 그 원인 로그(2.4절) 뒤 Warning이다. 그다음 World 범위에서 component가 사본을 받는다(`ApplyLoadedDefaultBlackboard`): 요청한 에셋이 지금 기본 에셋과 다르면 무동작(늦은 통지 — ERD64), 그 사이 사본이 생겼으면(`InitializeBlackboard`) 위 Info 뒤 무동작, 아니면 `InitializeBlackboard(layout)`(실패면 Warning)이다.
- 같은 에셋을 쓰는 component들은 사본 하나를 나눈다(AID2 — 공유 값).
- 사본의 key 이름은 에셋 Registry 이름 pool의 `Name`이다. 엔진은 AssetManager Registry에 엔진 이름 pool을 준다(EngineAssetsSubsystem). 그래서 World 쪽 `Name`으로 key를 찾을 수 있다.
- 시작 준비: 요청이 대기 중이면 `IsReadyToStart`가 거짓이다(33.4절 — UE에서 하드 참조가 레벨과 함께 로드된 시점과 같게).
- `OnUnregister`: slot을 놓는다(33.3절 4 — 대기 통지는 다시 오지 않는다). 사본은 2.5절대로 값과 함께 지운다. 기본 에셋이 그대로면 다음 등록에서 다시 요청한다.
- 의존: `Ai`의 private 의존에 `EngineAssets`를 더한다.

#### 2.11.3 패키지 저장·로드 왕복

- 에셋 필드(`parent`, `keys` — `entryName`·`keyType`의 모든 필드·`structDefault`·`instanceSynced`, EditorOnly `entryDescription`·`entryCategory`)가 에디터 패키지 저장·로드 뒤 같고, 다시 쓴 byte가 처음과 같다.
- 다른 패키지의 `parent`는 Hard 의존이다(부모가 함께 로드된다 — UE 하드 참조).
- 쿠킹 패키지에는 EditorOnly 필드가 없다.
- 로드한 에셋으로 만든 사본은 원본 사본과 key 번호·이름·종류·기본값이 같다.

### 2.12 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI1)에서 고친 것과 주의다.

- **전파 값 사본**: 동기 key 전파는 쓴 값의 사본(`BlackboardSyncedValue` — String·Struct는 할당한 사본)을 퍼뜨린다(UE `SetValue` 인자 사본). 상대 관찰자가 쓰는 쪽 값을 다시 쓰거나 다시 초기화해도 남은 상대는 처음 값을 받는다(전에는 쓰는 쪽 값 블록·String 버퍼를 가리켜 해제된 메모리를 읽을 수 있었다). 대상 component는 먼저 모은 뒤 차례로 쓴다.
- **재초기화 뒤 전파 안 함**: `SetValue`·`ClearValue`의 통지 안에서 자기 관찰자가 이 blackboard를 다시 초기화하면(사본이 바뀌면) Info 뒤 전파하지 않는다(같은 번호가 다른 key다 — UE는 새 사본의 그 번호를 퍼뜨린다).
- **지우기 전파**: 2.5절 `ClearValue` — UE처럼 지운 값을 복사한다.
- **등록 순회 중 변경**: `AiSystem::ForEachBlackboardComponent`를 도는 동안 등록·해제가 오면 Error `Blackboard registrations changed while they were being iterated`(계약 위반 — 메모리는 안전하지만 대상을 건너뛰거나 두 번 줄 수 있다).
- **controller 기본 동기 판단**(AI2 리뷰, 개정 31): 기본 참이던 `ShouldSyncBlackboardWith`를 UE처럼 에셋 관련성으로 바꿨다(2.6절). blackboard를 지정하지 않은 controller는 나누지 않는다.
- **주의(UE와 같음)**: 다른 에셋으로 다시 초기화해도 관찰자는 옛 key 번호로 남는다. `IsCompatibleWith`·`KeyId(Name)`은 두 사본의 key 이름이 같은 이름 pool의 `Name`이라는 전제를 쓴다(다른 Registry에서 만든 사본끼리는 거짓).
- **시험**: `Blackboard_SyncedPropagationReentry`(상대 관찰자가 쓰는 쪽에 긴 값을 다시 써도 세 번째가 처음 값을 받음, 자기 관찰자가 재초기화하면 전파 안 함).
