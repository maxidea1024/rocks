# StateTree — 2. 매개변수 묶음 `PropertyBag`(SR0)

[목차](README.ko.md)

## 2. 매개변수 묶음 `PropertyBag`(SR0)

### 2.1 UE 대응

UE 5.8 `CoreUObject/Public/StructUtils/PropertyBag.h`(1,476줄)·`Private/StructUtils/PropertyBag.cpp`(4,382줄)이다.

- **값**: `FInstancedPropertyBag`은 `FInstancedStruct Value` 하나다. 담긴 struct가 `UPropertyBag`(`UScriptStruct` 파생 — 서술 목록에서 만든 struct)이다.
- **struct 만들기**: `UPropertyBag::GetOrCreateFromDescs`(`:4149`)가 담당한다.
  - 서술 목록을 정리한다(`SanitizePropertyDescs`) → 해시(`CalcPropertyDescArrayHash`)를 계산한다 → 이름 `PropertyBag_<hash>`로 transient 패키지에서 찾고, 없으면 만든다.
  - id가 비어 있는 서술에는 새 Guid를 준다.
  - 같은 서술 목록이면 같은 struct를 나눠 쓴다. 쓰는 곳이 없으면 GC가 회수한다.
- **서술**: `FPropertyBagPropertyDesc`는 다음으로 이루어진다.
  - id(`FGuid`), 이름, 값 종류, 값 종류 객체(enum·struct·class), 컨테이너 종류(중첩 최대 2), 속성 플래그, Map 키 종류와 키 종류 객체;
  - 편집기 메타데이터.
- **값 종류** `EPropertyBagPropertyType`: Bool·Byte·Int32·Int64·Float·Double·Name·String·Text·Enum·Struct·Object·SoftObject·Class·SoftClass·Int8·Int16·UInt16·UInt32·UInt64. 컨테이너 `EPropertyBagContainerType`: None·Array·Set·Map.
- **변경**: `AddProperties`·`AddProperty`·`AddContainerProperty`·`AddMapProperty`·`RemovePropertiesByName`·`RenameProperty`·`ReorderProperty`·`DuplicateProperty`·`ReplaceAllPropertiesAndValues`.
  - 결과는 `EPropertyBagAlterationResult`다: Success·InternalError·PropertyNameEmpty·PropertyNameInvalidCharacters·SourcePropertyNotFound·TargetPropertyNotFound·TargetPropertyAlreadyExists·PropertyKeyTypeNotHashable.
  - 모든 변경은 새 서술 목록으로 새 struct를 얻은 뒤 값을 옮기는 방식이다(`MigrateToNewBagStruct` — `:2022`).
- **값 옮기기**: `CopyMatchingValues`(`:1158`)는 원천 서술마다 대상 서술을 찾는다(id나 이름으로). 찾으면 다음 순서로 판정한다.
  1. `CompatibleType`(`:1640`)이면 통째로 복사한다. 조건은 넷이다: 컨테이너가 같다, 값 종류가 같다, enum·struct는 같은 형식이다, Object는 cast할 수 있다.
  2. 아니면서 둘 다 컨테이너가 아니면 다음과 같이 변환한다.
     - 수끼리: 대상이 실수면 double을, 부호 없는 정수면 uint64를, 그 밖이면 int64를 거쳐 변환한다;
     - Object·Class끼리: cast할 수 있으면 복사한다.
  3. 그 밖은 건너뛴다(조용히 — UE).
- **읽기·쓰기**: `GetValueBool`…`GetValueSoftPath`, `SetValue*`, `GetArrayRef`·`GetSetRef`·`GetMapRef`. 결과는 `EPropertyBagResult`(Success·TypeMismatch·OutOfBounds·PropertyNotFound·DuplicatedValue)다.
- **이름 규칙**: `IsPropertyNameValid`(`:3505`)는 비어 있지 않고 `FName::IsValidXName`(금지 문자)을 통과해야 참이다. `SanitizePropertyName`은 금지 문자를 바꾸고, 빈 이름은 `Property`로 만든다.
- **저장**: struct 서술과 값이다(`FInstancedPropertyBag::Serialize`).

### 2.2 Rocks 모양

- **C++ 값 타입** `PropertyBag`(ObjectRuntime `Object/PropertyBag.h`):
  - 담는 것: 배치 공유 기록(`SharedPtr<const PropertyBagLayout>`)과 값(`InstancedStruct<>` — 담긴 struct가 그 배치의 런타임 struct다).
  - 이동 전용이고 `TryClone`이 있다. 비어 있으면 서술이 0개다.
  - API 이름은 UE 함수에서 `Value`를 뗀 Rocks 규칙이다(`GetBool`·`SetBool`…). 결과는 `Result<T>`이고, 오류는 아래 대응표를 따른다.
- **배치** `PropertyBagLayout`:
  - 담는 것: 서술 목록(정렬 — 2.4절), 서술 해시, XF10 런타임 struct 배치(`ErasedStructLayout` — 멤버 id = 서술 id), 등록 token.
  - TypeRegistry 하나에 묶인다. 같은 서술 목록이면 같은 배치를 나눠 쓴다(2.5절).
- **값 종류** `ValueKind::PropertyBag`(새 열거자 — [리플렉션 보강](../ReflectionExtensions.ko.md)에 B9n으로 더한다):
  - 놓일 수 있는 자리: 클래스 필드·struct 멤버·Array 원소·Map 값(InstancedStruct와 같은 자리).
  - wire는 새 `WireType::PropertyBag = 19`다(2.6절).
- **오류 대응**:

| UE | Rocks |
|---|---|
| `PropertyNotFound`·`SourcePropertyNotFound`·`TargetPropertyNotFound` | `NotFound` |
| `TypeMismatch` | `TypeMismatch` |
| `OutOfBounds` | `OutOfRange` |
| `DuplicatedValue`·`TargetPropertyAlreadyExists` | `AlreadyExists` |
| `PropertyNameEmpty`·`PropertyNameInvalidCharacters`·`PropertyKeyTypeNotHashable` | `InvalidArgument`(사유는 반환 사유 enum `PropertyBagError` — 도구가 진단을 가른다) |
| `InternalError` | 그 원인 오류(할당 실패 `OutOfMemory`, 등록 실패 그 코드) |

### 2.3 서술과 값 종류

`PropertyBagPropertyDesc`(리플렉션 struct — 서술 목록 자체를 에셋 편집 데이터로 다룬다):

| 필드 | 형식 | UE |
|---|---|---|
| `id` | `Guid` | `ID` |
| `name` | `Name` | `Name` |
| `valueType` | `PropertyBagPropertyType` | `ValueType` |
| `valueTypeId` | `TypeId`(enum·struct·클래스 — 없으면 0) | `ValueTypeObject` |
| `container` | `PropertyBagContainerType`(None·Array·Set·Map) | `ContainerTypes`(중첩) |
| `keyType`·`keyTypeId` | Map 키 | `KeyType`·`KeyTypeObject` |

`PropertyBagPropertyType`과 Rocks 값 종류:

| UE | Rocks `PropertyBagPropertyType` | 값 종류 |
|---|---|---|
| Bool | Bool | Bool |
| Byte·Int8·Int16·Int32·Int64·UInt16·UInt32·UInt64 | 같은 폭(Byte는 `UInt8`) | 정수 폭 그대로 |
| Float·Double | Float32·Float64 | Float32·Float64 |
| Name·String·Text | Name·String·Text | Name·Utf8String·Text |
| Enum·Struct | Enum·Struct | Enum·Struct(엔진·런타임 struct) |
| Object | Object | WeakObjectReference(2.8절 차이 1) |
| SoftObject | SoftObject | SoftObjectReference |
| Class | Class | ClassReference |
| SoftClass | 없음(2.8절 차이 2) | — |

- 컨테이너는 한 겹(Array·Set·Map)이다. UE의 두 겹 중첩(`FPropertyBagContainerTypes` 최대 2)은 들이지 않는다. XF10b 상자는 원소가 컨테이너인 경우를 받지 않기 때문이다(2.8절 차이 3).
- Set 원소와 Map 키는 Rocks 키 규칙을 따른다: 정수·enum·Name·String·Guid·Soft·Class를 받고, 실수·struct·Text·Object는 받지 않는다. 받지 않는 키는 `InvalidArgument`(사유 `KeyTypeNotHashable`)다.
- XF10 런타임 struct 멤버가 지금 받지 않는 종류(Name 단일 값과 원소·키, Text 단일 값 — XF10a 칸 변환은 Utf8String·Soft·Guid·ClassRef·weak·수·enum·struct이고, Text는 Map 값만이다)는 SR0a가 XF 칸 정규형에 더한다:
  - Name: pool 토큰이 아니라 표시 문자열을 `text` 칸에 담는다(wire String — B9c와 같다).
  - Text: `localized` 칸에 담는다.

  ExternalFieldStorage에 새 절(XF10g)로 적고 Sparks 세션에 알린다.

### 2.4 이름·id·정렬 규칙

- 이름은 비어 있지 않아야 한다. 금지 문자는 UE `MinimalInvalidNameCharacters`(`PropertyBag.cpp:1379` — `"` `'` `/` `.` `:` `&` `!` `?` `~` `\` 줄바꿈·CR·탭 `@` `#` `(` `)` `{` `}` `[` `]` `<` `>` `=` `;` `^` `%` `$` 역따옴표)다. 어기면 `InvalidArgument`(사유 `NameEmpty`·`NameInvalidCharacters`)다. `SanitizeName`(바꿀 문자 인자, 빈 이름은 `Property`)은 UE처럼 더 넓은 `InvalidNameCharacters`(`:1380` — 위에 공백·`,`·`|`·`+`·`*`를 더한 것)를 바꾼다.
- id가 0이면 더할 때 새 Guid를 준다(UE와 같다). 한 묶음 안에서 id와 이름은 각각 유일하다. 겹치는 이름은 `AlreadyExists`이고, 덮어쓰기 인자가 참이면 UE `bOverwrite`와 같다.
- 서술 순서는 사용자 순서다(UE `ReorderProperty`가 바꾼다). 해시는 순서를 포함한다.

### 2.5 배치 공유와 수명

- 배치표 `PropertyBagLayouts`는 TypeRegistry마다 하나다. TypeRegistry가 소유하고 `TypeRegistry::PropertyBagLayouts()`로 연다. 소유 스레드 전용이다(TypeRegistry 규칙).
- `GetOrCreate(descs)`는 다음 순서로 일한다.
  1. 서술을 검사한다(2.3·2.4절).
  2. 정규 byte열(서술 순서대로 id·이름·종류·type id·컨테이너·키)의 BLAKE3 해시를 계산한다. 앞 16 byte가 struct TypeId다.
  3. 표에서 해시로 찾는다. 있으면 그 기록을 나눠 쓴다.
  4. 없으면 런타임 struct를 등록한다. 도구 이름은 `PropertyBag_<해시 hex 32자>`이고, 멤버 FieldId는 서술 id다.
- 같은 TypeId에 다른 서술이 오는 해시 충돌은 Fatal이다. BLAKE3 128 bit 충돌이므로 계약 위반으로 본다.
- 수명:
  - 기록은 `SharedPtr`로 나눈다. 마지막 `PropertyBag`이 놓으면 기록이 등록을 해제하고 표에서 빠진다.
  - 값(`InstancedStruct`)은 TypeLease를 쥐고 있으므로, `PropertyBag`은 값을 먼저 소멸한 뒤 기록을 놓는다. 소멸 순서는 멤버 선언 순서로 지킨다.
  - UE는 GC가 회수하고, Rocks는 참조 계수로 결정적으로 회수한다.
- 서술이 담은 enum·struct·클래스 형식은 배치가 등록된 동안 의존으로 붙잡힌다(TypeRegistry 등록 규칙 그대로). 그래서 그 형식을 등록 해제하면 `Busy`다.

### 2.6 저장(wire PropertyBag = 19)

- payload의 첫 자리는 u32 서술 수이고, 그 수가 0이면 비어 있는 묶음이며 뒤가 없다.
- 서술마다 다음 필드를 이 순서로 쓴다: id Guid, 이름 String, 값 종류 u8, 값 type id Guid, 컨테이너 u8, 키 종류 u8, 키 type id Guid.
- 서술 뒤에는 값 Record 하나가 온다(schema = 배치 TypeId — 런타임 struct Record, InstancedStruct 17과 같은 내용).
- 원소·Map 값 자리에서는 앞에 u64 길이를 둔다(InstancedStruct와 같다).
- decode는 두 단계로 나뉜다.
  - 1단계: 서술을 읽어 검사한다 → `GetOrCreate`로 배치 기록을 얻는다 → 노드 기록에 보관한다.
  - 2단계: 그 배치로 값을 만들고 Record를 읽는다.
  - 서술 검사 실패는 `CorruptData`다. 서술이 가리키는 형식이 등록되어 있지 않으면 decode 정책 `unknownStructType`을 따른다(InstancedStruct와 같다 — Reject 또는 ReportAndClear).
- struct 버전 마이그레이션은 없다. 배치 TypeId가 서술 해시라서, 서술이 바뀌면 다른 struct가 된다.
- 담긴 enum·struct의 버전 마이그레이션은 중첩 struct 규칙 그대로다.
- 차이 단위(A5)는 묶음 통째다(InstancedStruct와 같다). UE의 속성별 override(`MigrateToNewBagInstanceWithOverrides` — 상태 매개변수의 override id 목록)는 소비자(StateTree SR2)가 id 목록으로 따로 가진다.

### 2.7 경로·텍스트·편집

- 경로:
  - 단계 `f.<member>`는 지금 배치의 멤버다. FieldId가 서술 id이므로 PathStep은 그대로다.
  - 문자열 경로는 InstancedStruct와 같은 resolver(객체 문맥 판)로 푼다(멤버 이름 = 서술 이름).
  - 끝 단계 연산 `PathReadPropertyBagDescs`는 서술 목록을 읽는다.
  - 서술 바꾸기는 경로 연산 `PathSetPropertyBagDescs`다(새 배치 뒤 id 대조 옮기기 — 2.1절 규칙).
- 텍스트(ReflectionText): `f=bag(<이름>:<종류>[=<값>],…)` 모양으로 서술과 값을 함께 대입한다. `f.<이름>=v`는 멤버 대입이다.
- 편집 메타데이터(UE `FPropertyBagPropertyDescMetaData`)와 속성 플래그는 들이지 않는다. 편집 표시는 CU1 메타데이터가 생길 때 서술에 EditorOnly 필드로 더한다.

### 2.8 UE와 다른 점

1. Object 값은 weak 참조다. UE는 강한 `TObjectPtr`다. InstancedStruct 담기 조건(강한 참조 없음)과 XF10(weak만 — XF-D5)을 따른다. 쓰는 쪽(StateTree 매개변수에 넣는 Actor 등)은 World handle이라 weak가 뜻에 맞다.
2. SoftClass가 없다. Rocks 클래스는 에셋이 아니라 등록 형식(TypeId)이다. 그래서 클래스는 `Class`(ClassRef) 하나로 가리킨다.
3. 컨테이너는 한 겹이다. 두 겹 중첩(UE `MaxNestedTypes` 2 — Array of Array)은 XF10b 원소 규칙이 막는다. 필요해지면 XF 확장과 함께 연다.
4. 맞지 않아 건너뛴 값 옮기기는 조용하지 않다. 옮기기(`MigrateTo`·`CopyMatchingValuesById`·`CopyMatchingValuesByName`)는 건너뛴 서술 id 목록을 선택 인자로 돌려준다. 호출자가 진단을 낸다(StateTree 컴파일은 Warning). UE는 아무것도 알리지 않는다.
5. 배치 회수는 참조 계수다. UE는 GC다.
6. 편집 메타데이터·속성 플래그가 없다(2.7절).

### 2.9 나눔

| 단계 | 내용 |
|---|---|
| SR0a | XF 칸에 Name·Text 단일 값을 더한다(XF10g). `PropertyBagLayout`·`PropertyBagLayouts`(TypeRegistry), C++ `PropertyBag`(서술 변경·옮기기·읽기·쓰기·컨테이너 접근 — 경로 연산 위), 저장 없는 시험 |
| SR0b | 값 종류 `PropertyBag`(B9n): MetaCompiler 철자 인식, 성질 표, wire 19 codec 두 단계, 경로 resolver·서술 연산, 텍스트 표기, 그래프 왕복 시험 |

- 단계마다 구현 → 리뷰어 1명 → 커밋·push다.
- SR0b는 MetaCompiler(C#)와 Core codec 사슬을 바꾼다. 착수 때 리플렉션 보강 문서에 B9n 절을 먼저 쓰고(스펙 먼저), MetaCompiler 세션에 알린다.

### 2.10 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| SRD11 | `PropertyBag`은 새 값 종류(B9n)이고 wire 19다. 묶음 struct를 InstancedStruct로 저장하지 않는다 | InstancedStruct decode는 struct ID로 형식을 연다. 묶음 struct는 저장된 서술에서 만들어야 하므로 서술이 값보다 먼저 와야 하고, 그것은 다른 wire다 |
| SRD12 | 배치 TypeId는 서술 정규 byte열의 BLAKE3 앞 128 bit다. 같은 서술이면 process·기계와 무관하게 같은 TypeId다 | UE는 64 bit 해시 이름이다. Rocks 형식 id는 Guid 128 bit이고, 콘텐츠 해시는 BLAKE3다(공용 모듈) |
| SRD13 | 배치 표는 TypeRegistry가 소유하고, 배치는 참조 계수로 해제한다 | 런타임 struct 등록은 TypeRegistry 단위다. GC가 없는 값 타입이 결정적으로 회수된다 |
| SRD14 | 맞지 않는 값 옮기기는 건너뛴 id를 돌려준다(2.8절 4) | 조용한 대체 금지 규칙. 형식은 UE와 같다(변환 규칙 그대로) |

### 2.11 시험

ObjectRuntime(SR0a):

- 서술 검사: 빈 이름, 금지 문자, 이름 겹침, id 겹침, 키로 받지 않는 종류, 값 type id 누락.
- 같은 서술이면 같은 배치(기록 공유)이고, 순서가 다르면 다른 배치다. 마지막 묶음이 놓으면 등록이 해제된다(TypeRegistry 조회 NotFound). 담긴 enum을 해제하면 Busy다.
- 종류마다 읽기·쓰기를 본다: 정수 폭 범위(UE 변환 규칙), Name·Text 단일 값, Soft·Class·weak, enum(형식 다름 TypeMismatch), struct(엔진 struct 멤버 Descend).
- Array·Set·Map 접근: 범위 밖은 `OutOfRange`, Set 중복은 `AlreadyExists`.
- 변경: 더하기(덮어쓰기 참·거짓)·지우기·이름 바꾸기·순서 바꾸기·복제(UE 이름 규칙 — 숫자 꼬리). 각 변경 뒤 남은 값을 보존한다.
- 옮기기: id 대조와 이름 대조, 수 변환(실수 ← 정수, 부호 없는 ← 부호 있는, 정수 ← 실수 자름 — UE `SetPropertyFromDouble` 규칙), Object·Class cast, 맞지 않는 것은 건너뛴 id 목록에 담는다.
- 복사(TryClone): 같은 배치를 공유하고, 값은 깊은 복사다.
- 이름 정리(`SanitizeName`).

ObjectSerialization(SR0b):

- 그래프 왕복: 빈 묶음, 모든 종류, 컨테이너, struct 멤버. Array 원소와 Map 값 자리.
- wire byte를 대조한다.
- 미등록 enum 서술은 decode 정책(Reject·ReportAndClear)을 따른다. 깨진 서술(종류 범위 밖, 같은 id 두 번)은 `CorruptData`다.
- 깊이 합 규칙을 본다(InstancedStruct와 같다).
- 경로 멤버 읽기·쓰기, 서술 바꾸기 연산, 텍스트 대입.
