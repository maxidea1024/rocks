# StateTree — 2. 매개변수 묶음 `PropertyBag`(SR0)

[목차](README.ko.md)

## 2. 매개변수 묶음 `PropertyBag`(SR0)

### 2.1 UE 대응

UE 5.8 `CoreUObject/Public/StructUtils/PropertyBag.h`(1,476줄)와 `Private/StructUtils/PropertyBag.cpp`(4,382줄)를 대조했다.

- **값**: `FInstancedPropertyBag`은 `FInstancedStruct Value` 하나다. 담긴 struct는 `UPropertyBag`(서술 목록에서 만든 `UScriptStruct` 파생)이다.
- **struct 만들기**: `UPropertyBag::GetOrCreateFromDescs`(`:4149`)가 한다.
  1. 서술 목록을 정리한다(`SanitizePropertyDescs`).
  2. 해시를 계산한다(`CalcPropertyDescArrayHash`).
  3. 이름 `PropertyBag_<hash>`로 transient 패키지에서 찾고, 없으면 만든다.
  4. id가 비어 있는 서술에는 새 Guid를 준다.

  같은 서술 목록이면 같은 struct를 나눠 쓰고, 아무도 쓰지 않으면 GC가 회수한다.
- **서술**: `FPropertyBagPropertyDesc`의 필드는 id(`FGuid`)·이름·값 종류·값 종류 객체(enum·struct·class)·컨테이너 종류(최대 2겹)·속성 플래그·Map 키 종류와 키 종류 객체·편집기 메타데이터다.
- **값 종류와 컨테이너**:
  - 값 종류 `EPropertyBagPropertyType`: Bool·Byte·Int32·Int64·Float·Double·Name·String·Text·Enum·Struct·Object·SoftObject·Class·SoftClass·Int8·Int16·UInt16·UInt32·UInt64.
  - 컨테이너 `EPropertyBagContainerType`: None·Array·Set·Map.
- **직렬화 버전**: 묶음 직렬화는 `FPropertyBagCustomVersion`(`PropertyBag.h:57-60`)으로 관리한다.
- **변경**: 모든 변경은 새 서술 목록으로 새 struct를 얻은 뒤 값을 옮긴다(`MigrateToNewBagStruct` — `:2022`).
  - 함수: `AddProperties`·`AddProperty`·`AddContainerProperty`·`AddMapProperty`·`RemovePropertiesByName`·`RenameProperty`·`ReorderProperty`·`DuplicateProperty`·`ReplaceAllPropertiesAndValues`.
  - 결과 `EPropertyBagAlterationResult`: Success·InternalError·PropertyNameEmpty·PropertyNameInvalidCharacters·SourcePropertyNotFound·TargetPropertyNotFound·TargetPropertyAlreadyExists·PropertyKeyTypeNotHashable.
- **값 옮기기**: `CopyMatchingValues`(`:1158`)는 원천 서술마다 대상 서술을 id나 이름으로 찾는다. 찾은 짝은 이 순서로 처리한다.
  1. 형식이 호환되면(`CompatibleType` — 아래) 값을 통째로 복사한다.
  2. 호환되지 않고 둘 다 컨테이너가 아니면 변환한다.
     - 수끼리(`IsNumericType`은 Bool을 포함한다 — `:1551`): 대상이 실수면 double, 부호 없는 정수면 uint64, 그 밖이면 int64를 거친다.
     - Object끼리(`IsObjectType`은 Object와 SoftObject를 함께 받는다 — `:1597-1598`)나 Class끼리: cast할 수 있으면 복사한다.
  3. 그 밖은 아무 알림 없이 건너뛴다.

  `CompatibleType`(`:1640-1695`)이 참이 되는 조건은 다음을 모두 만족할 때다.
  - 컨테이너가 같다.
  - 값 종류가 같다. 값이 enum·struct면 같은 형식이어야 하고, Object면 cast할 수 있어야 한다.
  - 키 종류가 같다. 키가 enum·struct면 같은 형식이어야 하고, Object면 cast할 수 있어야 한다.
  - Class 값의 cast 가능 여부는 보지 않는다.
- **읽기·쓰기**: `GetValueBool`…`GetValueSoftPath`, `SetValue*`, `GetArrayRef`·`GetSetRef`·`GetMapRef`. 결과 `EPropertyBagResult`는 Success·TypeMismatch·OutOfBounds·PropertyNotFound·DuplicatedValue다.
- **이름 규칙**:
  - `IsPropertyNameValid`(`:3505`): 이름이 비어 있지 않고 `FName::IsValidXName`(금지 문자 — 2.4절)을 통과해야 한다.
  - `SanitizePropertyName`: 금지 문자를 다른 문자로 바꾸고, 빈 이름은 `Property`로 만든다.
  - 서술 이름은 FName이라 대소문자를 구분하지 않고 비교한다.

### 2.2 Rocks 모양

- **C++ 값 타입** `PropertyBag`(ObjectRuntime `Object/PropertyBag.h`)
  - 값(`InstancedStruct<>`) 하나를 담는다. 담긴 struct는 배치 기록의 런타임 struct이고, 서술 목록은 그 기록에서 읽는다.
  - `PropertyBag`은 배치 기록을 소유하지 않는다. 값이 쥔 TypeLease가 기록을 붙잡는다(2.5절).
  - 이동 전용이고, 복제는 `TryClone`이다. 비어 있으면 서술이 0개다.
  - API 이름은 UE 함수 이름에서 `Value`를 뗀다(`GetBool`·`SetBool`…). 반환은 `Result<T>`이고 오류는 아래 표를 따른다.
- **배치 기록** `PropertyBagLayout`
  - 서술 목록(2.4절 순서), 서술 해시, XF10 런타임 struct 배치(`ErasedStructLayout` — 멤버 id는 서술 id), 등록 token을 담는다.
  - TypeRegistry 하나에 묶이고, 그 TypeRegistry의 배치 표가 소유한다(2.5절).
- **값 종류** `ValueKind::PropertyBag`
  - 새 열거자다. [리플렉션 보강](../ReflectionExtensions.ko.md)에 B9n으로 더한다.
  - 놓일 수 있는 자리는 InstancedStruct와 같다: 클래스 필드·struct 멤버·Array 원소·Map 값.
  - wire는 새 `WireType::PropertyBag = 19`다(2.6절).
  - 등록 형질은 InstancedStruct와 같은 `ContainsInstancedStruct`다. 그래서 InstancedStruct 안, 그리고 묶음의 struct 멤버 안에 놓일 수 없다(2.3절 담기 규칙).
- **오류 대응**

| UE | Rocks |
|---|---|
| `PropertyNotFound`·`SourcePropertyNotFound`·`TargetPropertyNotFound` | `NotFound` |
| `TypeMismatch` | `TypeMismatch` |
| `OutOfBounds` | `InvalidArgument`(Core에 범위 오류 코드가 없다 — `Array::TryRemoveAt`과 같다) |
| `DuplicatedValue`·`TargetPropertyAlreadyExists` | `AlreadyExists` |
| `PropertyNameEmpty`·`PropertyNameInvalidCharacters`·`PropertyKeyTypeNotHashable` | `InvalidArgument`. 사유는 반환 사유 enum `PropertyBagError`에 담아, 도구가 진단을 가를 수 있게 한다 |
| `InternalError` | 그 원인 오류(할당 실패면 `OutOfMemory`, 등록 실패면 그 코드) |

### 2.3 서술과 값 종류

`PropertyBagPropertyDesc`는 리플렉션하지 않는 C++ struct다(ObjectRuntime은 리플렉션 형식을 정의하는 모듈이라 자기 리플렉션 형식을 두지 않는다). 서술 목록은 묶음 값의 wire(2.6절)에 함께 저장되므로 따로 리플렉션할 필요가 없다. 이름은 Name 규칙(`NameTextEquals` — ASCII 대소문자 무시)으로 비교하는 UTF-8 `String`이다(배치 표가 Name pool 없이 다룬다).

| 필드 | 형식 | UE |
|---|---|---|
| `id` | `Guid` | `ID` |
| `name` | `String`(Name 규칙 비교) | `Name` |
| `valueType` | `PropertyBagPropertyType` | `ValueType` |
| `valueTypeId` | `TypeId`(enum·struct·클래스. 없으면 0) | `ValueTypeObject` |
| `container` | `PropertyBagContainerType`(None·Array·Set·Map) | `ContainerTypes`(중첩) |
| `keyType`·`keyTypeId` | Map 키 | `KeyType`·`KeyTypeObject` |

`PropertyBagPropertyType`의 번호는 영속 값이다. 해시 입력과 wire에 들어가므로, 번호를 바꾸면 형식 버전(2.6절)을 올린다.

| UE | Rocks `PropertyBagPropertyType` | 값 종류 | 런타임 struct 멤버 저장 |
|---|---|---|---|
| Bool | Bool | Bool | 칸 |
| Byte·Int8·Int16·Int32·Int64·UInt16·UInt32·UInt64 | 같은 폭(Byte는 `UInt8`) | 정수 폭 그대로 | 칸 |
| Float·Double | Float32·Float64 | Float32·Float64 | 칸 |
| String | String | Utf8String | 칸 |
| Name | Name | Name | 엔진 값 상자 멤버(아래) |
| Text | Text | Text | 엔진 값 상자 멤버(아래) |
| Enum·Struct | Enum·Struct | Enum·Struct(엔진·런타임 struct) | 칸(struct는 inner) |
| Object | Object | WeakObjectReference(2.8절 차이 1) | 칸 |
| SoftObject | SoftObject | SoftObjectReference | 칸 |
| Class | Class | ClassReference | 칸 |
| SoftClass | 없음(2.8절 차이 2) | — | — |

**Name·Text 멤버**

XF10 칸 정규형에는 Name 단일 값이 없다(`ErasedExternalMap.cpp:43-66` `TextKind`·`KeyKind`). 하지만 Core 칸을 넓히지 않고 엔진 값 상자 멤버로 둔다.

- 상자는 생성 템플릿 상자 `OpsOf<Name, ValueKind::Name>`·`OpsOf<Text, ValueKind::Text>`다. ScriptRuntime이 Sparks struct의 `Text`·`Text?` 멤버를 두는 길(ScriptRuntime 19-EI5b 23.12절, ExternalFieldStorage 28절 `:452`)과 같다.
- 그래서 Name 값은 Rocks Name 규칙(pool 토큰, `NameTextEquals`)을 그대로 따른다.

**컨테이너 상자 고르기**

생성 템플릿 상자는 C++ 원소 형식이 정해진 것에만 쓸 수 있고, enum·struct 원소는 실행 중에 형식이 정해지므로 형식 지움 상자(XF8 배열·XF9 Set·Map)를 쓴다. 형식 지움 Set·Map 칸에는 Name이 없다(`ErasedExternalMap.cpp:55-65` `KeyKind`·`MapValueKind`).

| 컨테이너 | 원소·키·값 | 상자 |
|---|---|---|
| Array | Bool·정수·실수·String·Name·Text·Soft·Class·weak | 생성 `Array<T>` 상자 |
| Array | enum·struct | 형식 지움 배열(XF8) |
| Set | Name | 생성 `Set<Name>` 상자 |
| Set | 그 밖의 키 종류(2.3절) | 형식 지움 Set(XF9) |
| Map | 키·값 모두 Name이 아님 | 형식 지움 Map(XF9 — 값 Text는 XF9b) |
| Map | 키나 값이 Name | 거부 — `InvalidArgument`(사유 `NameInErasedMap`). 형식 지움 Map에 Name 키·값을 더하는 Core 확장은 쓰는 곳이 생길 때 한다(2.8절 차이 4) |

**컨테이너**

- 컨테이너는 한 겹(Array·Set·Map)만 받는다. UE의 두 겹 중첩(`FPropertyBagContainerTypes` 최대 2)은 들이지 않는다(2.8절 차이 3).
- Set 원소와 Map 키는 Rocks 생성 키 규칙(리플렉션 보강 `:99`·`:558`)을 따른다.
  - 받는 종류: Bool·정수·enum·Name·String·Guid·Soft·Class.
  - 받지 않는 종류: 실수·struct·Text·Object. 받지 않는 키를 주면 `InvalidArgument`(사유 `KeyTypeNotHashable`)다.

**담기 규칙**

다음을 어긴 서술은 `InvalidArgument`(사유 `StructNotContainable`·`TooDeep`)다.

- 서술의 Struct 값 형식은 InstancedStruct 담기 조건(`detail::CheckInstancedStructContent`)을 지켜야 한다: 강한 참조, Registry 컨테이너, InstancedStruct·PropertyBag, Required, WorldOnly 소유자 요구가 모두 없어야 한다.
- 서술의 Struct 값 형식은 복사할 수 있어야 한다(복사 연산이 있음 — 단일 값과 컨테이너 원소 모두). 묶음은 값으로 복사되기 때문이다(SR2c1 리뷰).
- 묶음 struct의 깊이(멤버 struct 깊이 + 1)는 `MaxStructDepth`(16) 이하여야 한다. 놓인 자리의 위치 깊이와의 합은 InstancedStruct와 같은 규칙으로 encode·decode·경로가 본다.
- 묶음 안 묶음과 InstancedStruct 안 묶음은 놓을 수 없다(`ContainsInstancedStruct` 형질).
  - StateTree 노드 instance data가 매개변수 묶음을 담는 경우(RunParallelStateTree task의 `StateTreeReference` 매개변수)가 있다. 그래서 StateTree instance data의 기본값을 InstancedStruct에 두지 않는다. SR1 세부가 이 저장 자리를 정한다.

### 2.4 이름·id·정렬 규칙

- **이름 검사**: 이름은 비어 있지 않아야 한다. 금지 문자는 UE `MinimalInvalidNameCharacters`(`PropertyBag.cpp:1379`)다.
  - 금지 문자: `"` `'` `/` `.` `:` `&` `!` `?` `~` `\`, 줄바꿈·CR·탭, `@` `#` `(` `)` `{` `}` `[` `]` `<` `>` `=` `;` `^` `%` `$`, 역따옴표.
  - 어기면 `InvalidArgument`(사유 `NameEmpty`·`NameInvalidCharacters`)다.
- **이름 정리**: `SanitizeName`(바꿀 문자를 인자로 받는다. 빈 이름은 `Property`)은 UE처럼 더 넓은 `InvalidNameCharacters`(`:1380`)를 바꾼다. 위 금지 문자에 공백·`,`·`|`·`+`·`*`를 더한 집합이다.
- **id와 이름의 유일성**:
  - id가 0이면 더할 때 새 Guid를 준다(UE와 같다).
  - 한 묶음 안에서 id와 이름은 각각 유일하다. 이름 비교와 조회는 ASCII 대소문자를 무시한다(Rocks `Name` 같음 — UE FName과 같은 뜻). 해시는 저장된 철자를 그대로 쓴다.
  - 겹치는 이름은 `AlreadyExists`다. 덮어쓰기 인자가 참이면 UE `bOverwrite`와 같게 덮어쓴다.
- **순서**: 서술 순서는 사용자 순서다(UE `ReorderProperty`가 바꾼다). 해시는 순서를 포함한다.

### 2.5 배치 표와 수명

배치 표 `PropertyBagLayouts`는 TypeRegistry마다 하나이고, TypeRegistry가 소유한다.

**만들기 — `Acquire(descs)`**

1. 서술을 검사한다(2.3·2.4절).
2. 해시를 계산한다. 입력은 도메인·버전 접두 `rocks.propertybag.v1`에 정규 byte열(서술 순서대로 id·이름 철자·종류 번호·type id·컨테이너·키)을 붙인 것이다. BLAKE3 앞 16 byte가 struct TypeId다.
3. 표에서 해시로 찾는다. 있으면 그 기록 struct의 TypeLease를 돌려준다.
4. 없으면 런타임 struct를 등록한다.
   - 도구 이름은 두지 않고(숨김 — 등록이 도구 이름 있는 묶음 struct를 거부한다), 멤버 FieldId는 서술 id다.
   - 등록은 **배치 표 전용 표지**를 붙인다. 이 struct는 형식 조회(`Acquire`·`AcquireValueType`·`AcquireReferenceTarget`·`AcquireStructByNative`), 다른 등록의 참조 해석(struct 멤버·InstancedStruct Base·기반 형식 — 그 TypeId를 쓰면 NotFound라 묶음에 의존을 걸 수 없다), InstancedStruct 형 바꾸기·decode의 대상 조회, 그리고 등록 형식 전체 나열(`TypeRegistry::ListTypeVersions` — 쿠커 타입 표 지문, `TypeRegistry.h:315-324`, 그 밖의 형식 열거)에서 보이지 않는다. 그래서 묶음 밖에서는 그 형식의 lease를 잡을 수 없고, 그때 로드된 데이터에 따라 생기고 사라지는 묶음 struct가 쿠커 지문을 흔들지 않는다.

같은 TypeId에 다른 서술이 오면(해시 충돌) Fatal이다. BLAKE3 128 bit가 충돌한 것이므로 계약 위반으로 본다.

**스레드**

- 등록·해제는 TypeRegistry 규칙대로 생성 스레드 전용이다. 생성 스레드에서 `Acquire`를 부르면 등록까지 한다.
- 생성 스레드 밖에서 부르면 이미 등록된 배치만 연다. 배치 표를 직접 보지 않는다:
  1. 서술에서 계산한 TypeId로 TypeRegistry lease를 먼저 얻는다(Registry 잠금 — 숨김 표지 struct를 여는 배치 표 전용 조회).
  2. 배치는 그 lease의 struct 함수표 `constructContext`(배치 주소)에서 읽는다. lease가 있는 동안 등록이 살아 있으므로 배치도 살아 있다.
  3. lease를 얻지 못하면(등록 없음) `WrongThread`(사유 `LayoutNotRegistered`)다.
  - 생성 스레드 밖 decode가 묶음을 읽어야 하는 비동기 로드 경로가 생기면, 그 경로가 생성 스레드에서 서술 사전 등록 단계(`PropertyBagLayouts::Prepare(descs)`)를 먼저 부른다.
  - SR0b 착수 때 지금 graph decode가 도는 스레드를 대조해 시험으로 고정한다.

**수명**

- 기록은 배치 표가 소유한다. 묶음 값(InstancedStruct)이 쥔 TypeLease가 등록을 붙잡는다.
- 마지막 lease가 놓여도 그 자리에서 해제하지 않는다. lease 반환은 어느 스레드에서든 일어나기 때문이다.
- 생성 스레드의 회수 `PropertyBagLayouts::Collect()`가 기록마다 `Unregister`를 시도한다. 성공했을 때만 표에서 빼고 배치를 해제한다. 멤버 형식 revision 뒤 옛 묶음이 쥔 retired 배치는 레코드가 회수된 뒤에 뺀다(리플렉션 B9n4c — Docs/Design/ReflectionExtensions.ko.md 28.6절). 그 사이 다른 스레드가 lease를 얻어 `Busy`가 나오면 그 기록은 건너뛴다(다음 Collect가 다시 본다). retired 레코드 회수(`TypeRegistry::CollectRetired` — `TypeRegistry.h:143-147`)와 같은 방식이다. 등록이 살아 있는 동안 배치가 먼저 사라지는 일은 없다.
- `Collect`를 부르는 곳:
  - `Acquire`의 끝(생성 스레드일 때);
  - 엔진 프레임 끝(Engine Tick 끝 단계 — 객체 Registry의 TypeRegistry)과 에셋 회수 뒤. 다른 스레드에서만 묶음을 놓는 경우에도 기록이 쌓이지 않게 하는 주기 자리다. 엔진 자리는 묶음을 처음 쓰는 단계(StateTree SR2)가 단다;
  - TypeRegistry `Shutdown`(남은 lease가 있으면 Shutdown 규칙 그대로 Busy).
- 서술이 담은 enum·struct·클래스·interface 형식은 배치가 등록된 동안 배치가 쥔 lease로 붙잡힌다(멤버마다 하나 — Object·SoftObject 대상, Class Base 포함). 그래서 그 형식을 해제하려 하면 `Busy`다. 같은 서술이면 기록이 있든 없든 같은 결과가 된다(기록이 있는 동안 형식이 사라질 수 없다).

UE는 GC가 회수한다. Rocks는 lease 계수를 생성 스레드에서 거두어 결정적으로 회수한다.

### 2.6 저장(wire PropertyBag = 19)

**payload**

1. u8 형식 버전(지금 1). 영속 값이고, 서술 필드나 종류 번호가 바뀌면 올린다.
2. u32 서술 수. 0이면 빈 묶음이고 뒤에 아무것도 없다.
3. 서술마다: id Guid, 이름 String, 값 종류 u8, 값 type id Guid, 컨테이너 u8, 키 종류 u8, 키 type id Guid.
4. 값 Record 하나(schema = 배치 TypeId — InstancedStruct 17과 같은 내용).

원소·Map 값 자리에서는 앞에 u64 길이를 둔다(InstancedStruct와 같다).

**decode 두 단계**

- 1단계:
  1. 버전을 검사한다. 모르는 버전은 `CorruptData`다.
  2. 서술을 읽어 검사한다. 위반은 `CorruptData`다.
  3. 서술에서 TypeId를 다시 계산하고, 저장된 Record schema id와 다르면 `CorruptData`다. 저장된 id를 믿지 않는다.
  4. `Acquire`로 lease를 얻어 노드 기록에 보관한다.

  서술이 가리키는 형식이 등록되어 있지 않으면 decode 정책 `unknownStructType`을 따른다(Reject 또는 ReportAndClear — InstancedStruct와 같다).
- 2단계: 그 lease로 값을 만들고 Record를 읽는다. 값 Record 처리는 InstancedStruct codec 조각을 그대로 쓴다(`EncodeStructRecord`·`DecodeStructValue`·`InstancedContentScope`·깊이 검사).

**버전과 차이**

- 묶음 struct 자체에는 버전 마이그레이션이 없다. TypeId가 서술 해시라서 서술이 바뀌면 다른 struct가 된다. 담긴 enum·struct의 버전 마이그레이션은 중첩 struct 규칙 그대로다.
- 차이 단위(A5)는 묶음 통째다(InstancedStruct와 같다). 같음(ObjectSerialization `PropertyBagIdentical` — UE `Identical`, 세부는 리플렉션 보강 28.4절)은 서술 같음 + 멤버별 값 같음이다: Set·Map은 순서와 무관하게 원소·항목을 대조하고, Name은 `NameTextEquals`(ASCII 대소문자 무시), Text는 Text 같음, 실수는 비트 같음, struct 멤버는 Record byte 같음이다. 묶음 전체를 저장 byte 같음으로 정하지 않는다 — Set·Map byte는 삽입 순서를 따르고 Name은 철자를 그대로 쓴다.
- UE의 속성별 override(`MigrateToNewBagInstanceWithOverrides` — 상태 매개변수의 override id 목록)는 소비자(StateTree SR2)가 id 목록으로 따로 가진다.

### 2.7 경로·텍스트·편집

- **경로**
  - 단계 `f.<member>`는 지금 배치의 멤버다. FieldId가 서술 id라서 PathStep은 바뀌지 않는다.
  - 문자열 경로는 InstancedStruct와 같은 resolver(객체 문맥 판)로 푼다. 멤버 이름은 서술 이름이다.
  - 끝 단계 연산 `PathReadPropertyBagDescs`는 서술 목록을 읽는다.
  - 서술 바꾸기는 경로 연산 `PathSetPropertyBagDescs`다. 새 배치를 얻은 뒤 id로 짝지어 값을 옮긴다(2.1절 규칙).
- **텍스트(ReflectionText)**
  - `f=bag(<이름>:<종류>[=<값>],…)`는 서술과 값을 함께 대입한다.
  - `f.<이름>=v`는 멤버 하나를 대입한다.
- **소비자 경로**: 묶음은 값 순회(VisitValues)에 그대로 보인다.
  - 묶음 안 Soft 값은 쿠킹 참조 수집과 로드 의존에 잡힌다.
  - 묶음 안 Text 값은 현지화 수집(text-sync·text-check)에 잡힌다.
- **편집 메타데이터**: UE `FPropertyBagPropertyDescMetaData`와 속성 플래그는 들이지 않는다. 편집 표시는 CU1 메타데이터가 생길 때 서술에 EditorOnly 필드로 더한다.

### 2.8 UE와 다른 점

1. **Object 값은 weak 참조다.** UE는 강한 `TObjectPtr`다.
   - Rocks는 InstancedStruct 담기 조건(강한 참조 없음)과 XF10(weak만 — XF-D5)을 따른다.
   - 그래서 weak Object는 World handle(Actor·Component 등 실행 중 객체)만 뜻한다.
   - UE에서 Object 매개변수로 두던 에셋(montage·data asset 등)은 SoftObject로 둔다. UE에서 가져올 때(교환)도 대상 클래스가 에셋 클래스인 Object는 SoftObject로 옮긴다. 그래야 쿠킹 의존과 로드에 보인다.
2. **SoftClass가 없다.** Rocks 클래스는 에셋이 아니라 등록된 형식(TypeId)이다. 그래서 클래스는 `Class`(ClassRef) 하나로 가리킨다.
3. **컨테이너는 한 겹이다.** UE의 두 겹 중첩(`MaxNestedTypes` 2 — Array of Array)은 XF10b 원소 규칙이 막는다. 필요해지면 형식 버전을 올리고 XF 확장과 함께 연다.
4. **키 종류가 다르다**(Set 원소·Map 키 — UE `IsTypeHashable` 대비).
   - UE가 받는 Object 키와 hash 가능한 struct 키를 받지 않는다(Rocks 생성 키 규칙).
   - UE가 받는 Float·Double 키를 받지 않는다(실수 같음은 NaN·±0 때문에 키로 쓰기 어렵다 — Rocks 생성 키 규칙).
   - UE가 거부하는 Bool 키는 받는다(칸 정규형이 0·1이라 hash·같음이 정해진다). Text 키는 UE와 같이 거부한다.
   - Name 키·값 Map도 지금은 받지 않는다(2.3절 상자 표 — 형식 지움 Map 확장 뒤).
5. **옮기기 규칙이 다르다**(2.1절 대비).
   - Bool과 수 사이 변환은 UE와 같다.
   - weak Object와 SoftObject 사이는 변환하지 않는다. 뜻이 달라서다(실행 중 handle과 에셋 경로).
   - Class 값은 호환 판정에서 cast 가능 여부까지 본다. UE `CompatibleType`은 Class cast를 보지 않는데, 이것은 UE의 허술한 점이다.
   - Object·SoftObject 호환은 원천 대상이 대상 대상을 만족하는지(클래스 파생·interface 구현 — `TypeLease::SatisfiesReference`)로 본다. 판정은 두 배치가 쥔 lease로 한다.
   - 컨테이너 호환도 같은 판정이다: 원소·Map 값의 Class·SoftObject·Object 대상은 파생을 보고, Map 키는 `keyTypeId`가 정확히 같아야 한다. UE `CompatibleType`은 Class·Soft 대상과 Object 키 클래스를 보지 않는다.
   - 맞지 않아 건너뛴 값은 조용히 넘기지 않는다. 옮기기 함수(`MigrateTo`·`CopyMatchingValuesById`·`CopyMatchingValuesByName`)는 건너뛴 서술 id 목록을 선택 인자로 돌려주고, 호출자가 진단을 낸다(StateTree 컴파일은 Warning). UE는 아무것도 알리지 않는다.
6. **배치 회수는 lease 계수와 생성 스레드 회수다.** UE는 GC다.
7. **편집 메타데이터와 속성 플래그가 없다**(2.7절).
8. **지우기에 없는 이름이 있으면 `NotFound`다.** UE `RemovePropertiesByName`은 없는 이름을 무시한다. Rocks는 계약 위반을 알리고 묶음을 바꾸지 않는다.
9. **쓰기 검사**
   - enum 값은 선언된 값(Flags는 선언 비트의 OR)만 받는다(`InvalidArgument`). UE `SetValueEnum`은 값을 그대로 넣는다.
   - Class 값은 UE `SetValueClass`처럼 Base의 파생이어야 한다(`TypeMismatch`).
   - weak Object 값은 C++ `SetValue`가 handle을 그대로 둔다. 대상 생존·형식 확인은 ObjectRegistry를 쥔 쓰기 경로(경로 연산 — SR0b)가 한다(Core `WriteTargetValue`와 같은 분담). UE `SetValueObject`는 IsA를 본다.

### 2.9 나눔

| 단계 | 내용 |
|---|---|
| SR0a1 | TypeRegistry 숨김 표지(`TypeFlags::PropertyBag` — struct 전용, 도구 이름 색인에 넣지 않고 형식 조회·참조 해석·`ListTypeVersions`가 보지 않음, 배치 표 전용 조회 `AcquirePropertyBagStruct`), `PropertyBagLayout`·`PropertyBagLayouts`(TypeRegistry 소유, 생성 스레드 회수, 생성 스레드 밖 열기), C++ `PropertyBag`의 단일 값 멤버(수·String·Name·Text 상자·enum·struct·Soft·Class·weak): 서술 변경·옮기기·읽기·쓰기(`Identical`은 SR0b — 2.12절). 멤버 값은 값 칸(`ErasedStructSlots`)과 상자 저장소로 직접 다룬다(경로 연산은 SR0b) |
| SR0a2 | 컨테이너 멤버(2.3절 상자 표 — 생성 `Array<T>`·`Set<Name>` 상자, 형식 지움 배열·Set·Map)와 그 접근(원소 읽기·쓰기·더하기·지우기), 컨테이너 옮기기(같음은 SR0b) |
| SR0b | 값 종류 `PropertyBag`(B9n — [리플렉션 보강](../ReflectionExtensions.ko.md) 28절): SR0b1 = B9n1 값 종류·성질 표·MetaCompiler 철자·등록·생성 코드, SR0b2 = B9n2 wire 19·codec 두 단계·`PropertyBagIdentical`·그래프 왕복, SR0b3 = B9n3 경로·텍스트·JSON·값 순회, SR0b4 = B9n4 소비자(weak 교체·remap·차이 단위·bundle 태그·Inspector 읽기 전용) |

- 단계마다 구현 → 리뷰어 1명 → 커밋·push 순서다.
- SR0a1·SR0a2만으로는 묶음을 리플렉션 필드나 에셋에 저장할 수 없다. StateTree SR2(매개변수)의 선행은 SR0b다.
- SR0b는 MetaCompiler(C#)와 Core codec 사슬을 바꾼다. 착수 때 리플렉션 보강 문서에 B9n 절을 먼저 쓰고(스펙 먼저), MetaCompiler 세션에 알린다.

### 2.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD11 | `PropertyBag`은 새 값 종류(B9n)이고 wire 19다. 묶음 struct를 InstancedStruct로 저장하지 않는다. 값 Record 처리는 InstancedStruct codec 조각을 다시 쓴다 | InstancedStruct decode는 이미 등록된 struct를 ID로 연다. 묶음 struct는 저장된 서술로 만들어야 하므로 서술이 값보다 먼저 와야 하고, 그것은 다른 wire다 |
| SRD12 | 배치 TypeId는 `rocks.propertybag.v1` 접두를 붙인 서술 정규 byte열의 BLAKE3 앞 128 bit다. wire 첫 자리는 형식 버전이고, decode는 TypeId를 서술에서 다시 계산한다 | 같은 서술이면 process·기계와 무관하게 같은 TypeId가 된다. 버전과 도메인 접두가 있어야 서술 형식을 넓힐 수 있다. 저장된 id를 믿으면 손상을 놓친다. UE는 64 bit 해시 이름과 custom version을 쓴다 |
| SRD13 | 배치 표는 TypeRegistry가 소유한다. lease 0인 기록은 생성 스레드의 `Collect`가 거둔다(`Unregister` 성공 뒤에만 표에서 빼고 배치 해제, Busy는 건너뜀). 생성 스레드 밖 열기는 TypeRegistry lease를 먼저 얻고 배치를 lease에서 읽는다. 묶음 struct는 숨김 표지로 묶음 밖 lease와 전체 나열(쿠커 지문)에서 빠진다 | 등록·해제는 생성 스레드 전용이고, lease가 있으면 해제가 Busy다. 등록된 동안 배치가 살아 있어야 한다(XF10 계약). retired 레코드 회수와 같은 모양이다 |
| SRD14 | 맞지 않는 값 옮기기는 건너뛴 id를 돌려준다(2.8절 5) | 조용한 대체 금지 규칙. 변환 규칙은 UE와 같고, 다른 곳은 2.8절에 적었다 |
| SRD15 | Name·Text 멤버는 엔진 값 상자 멤버다. Core 칸 정규형은 넓히지 않는다 | ScriptRuntime 23.12절이 같은 길을 쓴다. Name이 pool 토큰 규칙을 그대로 따르고, 경로 읽기에 pool 문맥이 따로 필요 없다 |

### 2.11 시험

ObjectRuntime(SR0a1·SR0a2 — 컨테이너 항목은 SR0a2):

- 서술 검사: 빈 이름, 금지 문자, 이름 겹침(대소문자만 다른 경우 포함), id 겹침, 받지 않는 키 종류, Bool 키 허용, 값 type id 누락, 담을 수 없는 struct(강한 참조·InstancedStruct·Required), 깊이 초과.
- 배치 공유와 회수:
  - 같은 서술이면 같은 배치이고, 순서가 다르면 다른 배치다.
  - 마지막 묶음이 놓인 뒤 `Collect`하면 등록이 해제된다(TypeRegistry 조회 NotFound). `Collect` 전에는 등록이 살아 있다.
  - 담긴 enum을 해제하려 하면 Busy다.
  - 다른 스레드에서 묶음을 소멸한 뒤 생성 스레드에서 `Collect`해 거둔다.
  - 생성 스레드 밖 `Acquire`: 등록된 배치는 열리고, 없는 배치는 `WrongThread`다.
  - 숨김: 도구 이름 조회와 InstancedStruct 형 바꾸기가 묶음 struct를 찾지 못하고, `ListTypeVersions` 결과가 묶음을 만들기 전·뒤로 같다.
  - 경쟁: 다른 스레드 `Acquire`가 lease를 얻은 뒤 생성 스레드 `Collect` — 명시 gate(다른 스레드가 lease를 얻은 뒤 신호, Collect 뒤 신호)로 순서를 정해 Collect가 Busy로 건너뛰고 배치가 산 것을 본다(sleep·경쟁 운 없음).
  - 상자 표: Map의 Name 키·값 거부 사유, `Set<Name>`·`Array<Name>`·`Array<Text>`·enum 원소 배열·enum 키 Map.
- 종류마다 읽기·쓰기:
  - 정수 폭 범위(UE 변환 규칙);
  - Name(대소문자 무시 같음)·Text 상자 멤버;
  - Soft·Class·weak;
  - enum(다른 형식이면 TypeMismatch);
  - struct(엔진 struct 멤버 Descend).
- Array·Set·Map 접근: 범위 밖은 `InvalidArgument`, Set 중복은 `AlreadyExists`, Name 키.
- 변경: 더하기(덮어쓰기 참·거짓)·지우기·이름 바꾸기·순서 바꾸기·복제(UE 이름 규칙 — 숫자 꼬리). 각 변경 뒤 값이 남는다.
- 옮기기:
  - id 짝과 이름 짝;
  - 수 변환(실수 ← 정수, 부호 없는 ← 부호 있는, 정수 ← 실수 자름 — UE `SetPropertyFromDouble` 규칙, Bool ↔ 수);
  - Object cast, Class cast;
  - weak ↔ Soft는 건너뛴다;
  - 맞지 않는 것은 건너뛴 id 목록에 들어간다.
- 복제(TryClone): 같은 배치를 공유하고 값은 깊은 복사다.
- 이름 정리(`SanitizeName`).

ObjectSerialization(SR0b):

- 그래프 왕복: 빈 묶음, 모든 종류, 컨테이너, struct 멤버, Array 원소와 Map 값 자리.
- wire byte 대조. 형식 버전 byte가 있어야 한다.
- 손상과 정책:
  - 모르는 형식 버전은 `CorruptData`다.
  - 깨진 서술(종류 범위 밖, 같은 id 두 번)은 `CorruptData`다.
  - 서술에서 계산한 TypeId와 Record schema id가 다르면 `CorruptData`다.
  - 등록되지 않은 enum 서술은 decode 정책(Reject·ReportAndClear)을 따른다.
- 깊이 합 규칙(InstancedStruct와 같다). InstancedStruct 안 묶음은 거부한다.
- 같음 비교(`Identical` — 삽입 순서만 다른 Set·Map, 대소문자만 다른 Name은 같음)와 경로 멤버 읽기·쓰기, 서술 바꾸기 연산, 텍스트 대입.
- 소비자: 묶음 Soft 값이 쿠킹 참조 수집에 잡히고, 묶음 Text 값이 현지화 수집에 잡힌다.

### 2.12 SR0a1 구현에서 정한 점

- **파일**: ObjectRuntime `Object/PropertyBagTypes.h`(종류·컨테이너·사유 enum, 서술, 이름 검사·정리), `Object/PropertyBagLayout.h`(배치 하나 — 서술·필드 스키마·멤버·값 연산·상자 함수표·`ErasedStructLayout`·token, `PropertyBagLayoutOf`), `Object/PropertyBagLayouts.h`(표 — `Acquire`·`Collect`·`TypeIdOf`), `Object/PropertyBag.h`(값). ObjectRuntime private 의존에 ContentHashing을 더했다(배치 ID BLAKE3).
- **숨김 표지**: `TypeFlags::PropertyBag = 128`(struct 전용 — 등록은 도구 이름이 있으면 InvalidArgument). `AcquireValueType`은 NotFound, `ListTypeVersions`는 세지 않는다. 표 전용 조회는 TypeRegistry private `AcquirePropertyBagStruct`(PropertyBagLayouts가 friend)다. 함수표 `nativeType`이 배치 주소라 `PropertyBagLayoutOf(lease)`가 배치를 읽는다.
- **TypeRegistry 소유**: TypeRegistry가 `PropertyBagLayouts` 멤버를 갖는다(`PropertyBags()`). `Shutdown`이 먼저 `Collect`하고 남은 배치가 있으면 Busy다. `CollectRetired`에는 걸지 않는다 — `Unregister`가 끝에 `CollectRetired`를 부르므로 거기서 `Collect`를 부르면 재진입이 된다(`Collect`는 재진입하면 0을 돌려주는 표지도 둔다). `Unregister`·`RevertRevision`은 Busy이고 배치 표가 비지 않았으면 `Collect`로 거둔 뒤 한 번 다시 한다(리플렉션 B9n4a — lease 0 배치가 멤버 타입을 붙잡아 모듈 해제가 Busy가 되지 않게, Docs/Design/ReflectionExtensions.ko.md 28.6절).
- **배치 만들기**: 멤버마다 값 형식의 lease를 배치가 쥔다(`MemberTypeLease` — enum·struct, Object·SoftObject 대상 클래스·interface, Class Base). 묶음 struct 등록의 의존은 enum·struct만 붙잡으므로 클래스는 이 lease가 붙잡는다. 멤버 struct는 `CheckInstancedStructContent`·깊이(멤버 깊이 + 1 ≤ 16)를 본다(값 연산이 그 레코드를 가리킨다). type id가 없으면 `NotFound`(`TypeNotFound`), 종류가 다른 레코드면 `InvalidArgument`(`TypeKindMismatch`)다. Name·Text는 `MakeExternalFieldOps<Name·Text>` 상자 멤버다.
- **enum 기본 값**: 미선언 값의 대체 규칙 `EnumReplacementValue(schema, 0)`이다 — 0이 선언됐으면 0, 아니면 첫 열거자, Flags는 0. UE는 0 메모리인데, 0이 열거자가 아닌 enum이면 Rocks 저장 decode가 그 값을 CorruptData로 거부하기 때문이다.
- **수 쓰기**: `SetInt64`·`SetUInt64`·`SetFloat64`·`SetBool`은 멤버 종류로 변환하되 좁은 정수 범위 밖·음수의 부호 없는 종류·실수의 정수 범위 밖·Float32 범위 밖 유한 값·NaN의 Bool·정수 변환은 Overflow다(UE `SetPropertyFromInt64` 등은 자르고, NaN을 참으로 본다 — 2.8절 5와 같은 뜻). 무한대와 NaN의 실수 대입은 그대로다. 옮기기의 같은 경우는 건너뛴 id다. enum 멤버는 수 쓰기를 받지 않는다(TypeMismatch — `SetEnum`).
- **옮기기**: enum은 수 변환에 넣지 않는다(같은 enum의 호환 복사만 — 다른 enum·수와 사이는 건너뜀). UE `IsNumericType`도 Enum을 빼므로 UE와 같다. `CopyMatchingValues*`는 TypeRegistry 인자가 없다(호환 판정은 배치가 쥔 lease로 한다).
- **배치 표 비용**: 생성 스레드 `Acquire`는 새 기록을 만든 때만 `Collect`한다(같은 배치를 다시 열 때는 표 전체를 돌지 않는다 — 나머지는 엔진 프레임 끝·Shutdown의 Collect). 기록 찾기는 선형이다(한 TypeRegistry의 서로 다른 서술 목록 수는 적다 — 측정에서 문제가 되면 TypeId 색인을 둔다).
- **Shutdown 순서**: TypeRegistry `Shutdown`은 닫기 전에 배치를 거두고, 남은 배치(묶음 lease)가 있으면 닫지 않고 Busy다(그동안 Acquire는 열려 있다). 헤더 계약에 적었다.
- **`Identical`은 SR0b로 옮긴다**: struct 멤버 같음은 ObjectSerialization의 Record(`SaveStructRecord`)로만 가를 수 있다(ObjectRuntime에는 struct 값 같음 연산이 없다). 값 같음은 codec과 함께 둔다.
- **`DuplicateProperty`**: 끝에 더한다(UE `AddProperties`). 이름 번호는 UE FName 규칙(`_N` — 0으로 시작하지 않는 숫자, 없으면 `_2`부터).
- **시험**(ObjectRuntime `PropertyBagTests.cpp`): `PropertyBag_DescriptorValidation`·`LayoutSharingHidingAndCollect`(숨김 조회·등록 참조 거부·Shutdown Busy)·`OffThreadAcquireAndCollect`(gate 넷)·`SingleValues`(실수 경계·enum 선언 값·0 없는 enum·Flags·Class Base)·`Alterations`·`MigrationAndCopy`·`BoxedAndStructMembersSurviveChanges`·`InterfaceTargetMigration`·`NameRules`.

### 2.13 SR0a2 컨테이너 설계

**서술 검사**(2.3절 상자 표·키 규칙 — `ValidateBagDescs`)

| 컨테이너 | 값 종류(`valueType`) | 키(`keyType`·`keyTypeId`) | 거부 |
|---|---|---|---|
| Array | 모든 종류(원소) | 없음 | — |
| Set | Bool·정수·enum·Name·String·SoftObject·Class(원소) | 없음 | 실수·Text·struct·Object 원소는 `KeyTypeNotHashable` |
| Map | Name을 뺀 모든 종류(값) | Bool·정수·enum·String·SoftObject·Class. enum·SoftObject·Class 키는 `keyTypeId`가 있어야 한다 | 키 없음은 `KeyTypeMissing`, Name 키·값은 `NameInErasedMap`, 실수·Text·struct·Object 키는 `KeyTypeNotHashable` |

- 키·원소 enum·struct·참조 대상은 단일 값과 같은 검사(등록·종류·담기 조건·깊이)를 거치고, 배치가 lease로 붙잡는다(값 형식은 `MemberTypeLease`, Map 키는 `MemberKeyLease`).
- 원소 수 상한은 `MaxArrayElements`(Sparks 컨테이너 필드와 같다)다. 넘는 더하기는 `CapacityExceeded`다.

**상자**(멤버 `box` — XF10b)

- 생성 상자: Array의 Bool·정수·실수·String·Name·Text·SoftObject·Class·Object 원소는 `MakeExternalFieldOps<Array<T>, Kind>`다. 참조 원소의 C++ 형식은 `SoftObjectRef<Object>`·`ClassRef<Object>`·`WeakObjectRef<Object>`(대상 형식은 필드 스키마 element.type — ScriptRuntime과 같다). Name 원소 Set은 `MakeExternalFieldOps<OrderedSet<Name>, ValueKind::Name>`이다.
- 형식 지움 상자: enum·struct 원소 Array는 `ErasedArray`(XF8), 그 밖의 Set과 모든 Map은 `ErasedMap`(XF9)이다. 상자 함수표 문맥은 배치가 쥔 그 멤버의 필드 스키마이고, `shapeBox`가 그 스키마로 원소 형식(`SetEnumElements`·`SetStructElements`)과 Set·Map 형식(`ErasedMapShapeOf`)을 채운다. native 표지는 ExternalFieldOps 계약대로 둔다(enum 원소·키·값은 `ErasedValueNativeType`, struct 원소·값은 그 레코드 native 키).

**접근**(UE `FPropertyBagArrayRef`·`FPropertyBagSetRef`·`FPropertyBagMapRef` 대응)

- 읽기 View와 쓰기 Ref를 나눈다: `PropertyBagArrayView`·`PropertyBagArrayRef`(View를 잇는다), Set·Map도 같다. `PropertyBag::GetArray(name) const`가 View를, `GetMutableArray(name)`이 Ref를 준다(Set·Map도 같다). 이름이 없으면 `NotFound`, 그 컨테이너가 아니면 `TypeMismatch`다. View·Ref는 배치를 lease 없이 가리키므로 묶음의 서술 변경·대입·`Reset`·이동(원천 쪽)·소멸 전까지만 유효하다.
- 원소·키·값은 `FieldValue`로 읽고 쓴다(단일 값 `GetValue`·`SetValue`와 같은 검사 — 종류, enum 선언 값, Class Base 파생, 좁은 정수 범위). struct 원소·값은 주소로 읽고(`GetStruct`), 깊은 복사로 쓴다(`SetStruct`·`AddStruct`).
- 찾기(Set `Contains`·`Remove`, Map `Contains`·`Find`·`FindStruct`·`Remove`)는 종류·enum ID만 검사한다(다르면 `TypeMismatch`). 범위 밖 정수·선언되지 않은 enum·파생이 아닌 Class는 들어 있을 수 없으므로 오류가 아니라 없음(`Contains` 거짓, 그 밖 `NotFound`)이다(UE와 같다).
- 사본 함수(`GetValues`·`GetKeys`)는 out 끝에 덧붙이고, 실패하면 out을 부르기 전 크기로 되돌린다.
- Array: `Num`·`GetValue`·`GetStruct`(View), `SetValue`·`SetStruct`·`GetMutableStruct`·`AddValue`·`AddStruct`·`AddDefault`·`InsertDefault`·`RemoveAt`·`Empty`(Ref). 범위 밖 순번은 `InvalidArgument`다(Core `Array::TryRemoveAt`·경로 `IndexOutOfRange`와 같다). 기본 원소는 단일 값 기본과 같다(enum은 `EnumReplacementValue`).
- Set: `Num`·`Contains`·`GetValues`(넣은 순서의 사본 — View), `Add`(있으면 `AlreadyExists`)·`Remove`(없으면 `NotFound`)·`Empty`(Ref).
- Map: `Num`·`Contains`·`Find`(없으면 `NotFound`)·`FindStruct`·`GetKeys`(넣은 순서의 사본 — View), `Add(key)`(기본 값 — 있으면 `AlreadyExists`, UE `Add(Key)`), `Set(key, value)`·`SetStruct`(있으면 값 교체 — UE `Add(Key, Value)`)·`Remove`(없으면 `NotFound`)·`Empty`(Ref).
- Set·Map은 순번 접근을 두지 않는다. Core 순서 Map은 지운 칸을 남겨 순번이 안정되지 않으므로, 순회는 키·원소 사본(`GetKeys`·`GetValues`)으로 한다. UE는 sparse 순번으로 돈다.
- 단일 값 API(`GetValue`·`SetValue`·`GetInt64`…)는 컨테이너 멤버에 `TypeMismatch`다.

**옮기기**: 컨테이너는 호환일 때만 통째로 복사한다(2.1절 — 컨테이너·원소·키 같음, Object·Class 원소는 단일 값과 같은 만족 판정). 원소 수 변환은 하지 않고 건너뛴 id에 넣는다(UE와 같다 — UE도 컨테이너는 `CompatibleType`일 때만 옮긴다).

- 형식 지움 상자(ErasedArray·ErasedMap)는 상자 값 연산 copy로 옮기지 않는다. 그 copy는 원천 상자의 형식(원천 배치가 소유한 struct 값 연산 주소, Set·Map 키·값 type)을 옮기므로, 원천 배치가 거둬지면 매달리고 파생 대상으로 옮긴 Set·Map은 대상 필드 스키마와 형식이 어긋난다.
- 그래서 대상 상자(대상 배치의 `shapeBox`가 채운 형식)를 그대로 두고 원소·칸마다 깊은 복사한다(struct는 대상 배치의 `StructOps`로 만든다). 새 상자에 만든 뒤 교환하므로 실패하면 대상이 그대로다.
- 접근(Ref)도 struct 원소·값을 상자의 연산이 아니라 배치의 `StructOps`로 만든다. 그래서 상자 안 형식은 늘 그 묶음 배치의 것이다(불변식).

**시험**(ObjectRuntime `PropertyBagContainerTests.cpp`): `PropertyBag_ContainerDescriptors`·`ContainerArrays`(상한 `MaxArrayElements` 포함)·`ContainerSets`·`ContainerMaps`(찾기의 없음 규칙 포함)·`ContainerMigration`·`ContainerLayoutChanges`(사본 없이 변경 두 번과 `Collect` 뒤 상자 형식 = 지금 배치, 파생 대상 Set·Map)·`ContainerAllocationFailures`(실패 allocator — 더하기·Map 넣기·바꾸기·사본이 실패하면 그대로).
