## 1. 저장과 공통 규칙

### 1.1 블록

편집 값은 스키마마다 블록 포인터 하나에 둔다(EM-D1). 선언은 `Core/Source/Runtime/MetaSchema/Public/Meta/EditorMetadata.h`에 둔다.

```cpp
// 필드 노출이다(UiToolkit 7.3 (a)).
enum class EditExposure : uint8 { None, Edit, DisplayOnly };
// 편집 위치다(UiToolkit 7.3 (a) — 원형·배치 인스턴스).
enum class EditScope : uint8 { Any, Archetype, Instance };

// 값 없는 필드 지정자다(2장).
enum class FieldEditFlags : uint32 {
    None = 0,
    Advanced = 1 << 0,        // 고급 묶음(UE AdvancedDisplay)
    InlineToggle = 1 << 1,    // 이 bool은 다른 필드의 인라인 체크 상자다(3.5절)
    NoInlineToggle = 1 << 2,  // 이 필드에 인라인 체크 상자를 띄우지 않는다
    MultiLine = 1 << 3,
    FixedUnits = 1 << 4,      // 표시 단위를 Units로 고정한다(UE ForceUnits)
    NoClear = 1 << 5,
    AllowAbstract = 1 << 6,
    FixedSize = 1 << 7,       // 배열 원소 더하기·지우기 없음(UE EditFixedSize)
    FixedOrder = 1 << 8,      // 원소 끌어 옮기기 없음(UE EditFixedOrder)
    NoDuplicate = 1 << 9,     // 원소 복제 없음(UE NoElementDuplicate)
    FlattenStruct = 1 << 10,  // struct 머리 행 없이 멤버를 한 단계 위로(UE ShowOnlyInnerProperties)
    NoAlpha = 1 << 11,        // 색 alpha 편집 없음(UE HideAlphaChannel)
    NoReset = 1 << 12,        // 되돌리기 열 없음(UE NoResetToDefault)
    RebuildOnChange = 1 << 13,// 값이 바뀌면 Inspector가 행 구조를 다시 짓는다(UE ForceRebuildProperty)
    ExclusiveMin = 1 << 14,   // Min 끝을 뺀다(2.3절)
    ExclusiveMax = 1 << 15,
    Instanced = 1 << 16,      // 안쪽 객체를 만들어 담는 참조(UE Instanced — 2.6절)
};

// 숫자 한정자 값이다. 필드 값 형식에 맞는 종류만 쓴다(정수 필드 Int·UInt, 실수 필드 Float).
struct EditNumber {
    enum class Kind : uint8 { None, Int, UInt, Float } kind = Kind::None;
    int64 integer = 0;       // Int
    uint64 unsignedValue = 0;// UInt
    double real = 0.0;       // Float
};

struct FieldEditorMeta {
    EditExposure exposure = EditExposure::None;
    EditScope scope = EditScope::Any;
    uint32 flags = 0;                       // FieldEditFlags
    Span<const char> category{};            // "A|B" — 7.3 (d)
    Span<const char> help{};                // 7.3 (b), MaxHelpBytes
    EditNumber min{}, max{}, sliderMin{}, sliderMax{}, step{};
    double sliderExponent = 0.0;  // 0이면 지정하지 않은 것(1과 같다)
    DisplayUnit units = DisplayUnit::None;
    EditConditionProgram enableIf{};        // 3장
    EditConditionProgram showIf{};
    Guid options{};                         // 후보 함수 ID(2.5절 — FunctionId는 Guid)
    TypeId optionsType{};                   // 함수를 찾기 시작할 타입(멤버 함수는 필드를 선언한 타입, static은 Type::의 Type —
                                            // TypeRegistry::FindFunction(type, id)가 기반 사슬을 본다, CU1c2)
    bool optionsStatic = false;
    Span<const TypeId> allowedTypes{};      // 2.6절
    Span<const TypeId> excludedTypes{};
    TypeId mustImplement{};
    Guid displayAfter{};                    // 같은 타입 필드 ID(2.2절)
    Span<const char> elementTitle{};        // "{member} - {other}" 형식(2.7절)
    Span<const char> assetBundles{};        // FieldSchema에서 옮김(EM-D2)
};

struct TypeEditorMeta {
    Span<const char> displayName{}, category{}, help{};
    // ';'로 이은 정규 범주 경로 목록(UiToolkit 7.3 (e))이다.
    Span<const char> hideCategories{}, showCategories{}, autoExpandCategories{},
        autoCollapseCategories{}, prioritizeCategories{};
    uint32 flags = 0;  // TypeEditFlags: HiddenInPicker, NotPlaceable, CollapseCategories
    // 자기 선언 필드 중 편집 블록이 있는 필드의 ID를 선언 순서로 둔다(개정 16). 상속하지
    // 않는다 — 표시 순서(2.2절)는 소비자가 조상부터 이어 만든다. 비면 순서 정보가 없다.
    Span<const Guid> fieldOrder{};
};

struct EnumEditorMeta {
    Span<const char> displayName{}, category{}, help{};
    // values와 같은 순서의 열거자 도움말이다(비면 없음).
    Span<const Span<const char>> enumeratorHelp{};
};
```

- `FieldSchema`·`TypeSchema`·`EnumSchema`에 `const FieldEditorMeta* editor = nullptr`(타입·enum도 같은 꼴)를 더한다. 함수 표시 메타(CU2 — UiToolkit 7.3 (c))는 `FunctionSchema`에 같은 꼴로 두되 FR2 단계에서 넣는다.
- **선언 순서(`fieldOrder`):** 스키마 `fields`는 안정 ID 순으로 정렬되어(MetaCompiler `SchemaValidator.BuildFields`) 선언 순서를 잃는다. 2.2절 표시 순서는 이 목록으로 되살린다. 등록은 각 ID가 그 타입 필드 표(상속 포함)에 있고 반복되지 않는지 검사하고(`InvalidArgument`) 깊게 복사한다. 범주 목록 병합(2.9절)은 own 목록을 그대로 둔다. 소비자(Strata Inspector 29장)는 조상부터 각 타입의 목록을 잇고, 목록에 없는 필드는 그 뒤에 스키마 순서로 둔다.
- 상속 필드 판정(편집 조건 대상·`DisplayAfter`)은 필드 ID로 한다. 이름은 바뀌어도 ID는 안정이다([리플렉션 안정 ID](../ReflectionFoundations.ko.md)).
- **등록이 깊게 복사한다.** 지금 `displayName`·`category`를 등록이 복사하는 것과 같다(클래스 `TypeRegistryRegister.cpp:576, 981`, struct `TypeRegistryRegisterStruct.cpp:285, 443`). 블록과 그 안 Span·편집 조건 표를 한 할당 안에 복사한다.
- **등록이 의미까지 검사한다.** 형식(종류에 맞지 않는 EditNumber, 알 수 없는 플래그 비트)뿐 아니라 1.7절 의미 규칙(범위 순서, 단위 대상, 편집 조건 표의 형식·필드 ID 존재)도 등록 `InvalidArgument`다. MetaCompiler를 거치지 않는 발급자(Sparks·수동 등록)가 있기 때문이다.
- **상속 필드 대조:** 다른 모듈 기반 클래스 필드를 등록이 대조하는 곳(`TypeRegistryRegister.cpp:319` — 지금 `assetBundles`를 byte로 비교)은 블록을 깊게 비교한다.
- **편집 데이터가 꺼진 빌드:** 생성 코드가 `#if ROCKS_WITH_EDITOR_DATA` 안에서만 블록을 만든다. 끄면 포인터가 null이고 블록 문자열·표가 바이너리에 없다. 소비처는 null을 "편집 메타 없음"으로 읽는다(편집기는 늘 켠 빌드다).
- **실행 스키마에 남는 것**(UiToolkit 7.3 (b) 셋째 항):
  - 필드 `displayName`(콘솔 설정 도움말 — `ConsoleSettings.cpp:642-644`).
  - 설정 struct 멤버의 `Help`: 설정 스키마 `SettingsFieldSchema`(`Meta/SettingsSchema.h:57-61`, `consoleName` 옆)에 `help`를 더한다. 콘솔 설정 도움말은 `help`를 먼저 쓰고 없으면 `displayName`을 쓴다(CU1b).
  - 명령줄 Command struct의 `Help`: 리플렉션 스키마가 아니라 AppInfo 생성 바인더 스키마의 `help`다([AppInfo·CommandLine](../AppInfoCommandLine/README.ko.md) 13장).
  - 치트 함수 `Help`: 함수 표시 메타(FR2) 때 실행 함수 스키마에 둔다.
  - enum 열거자 `displayName`·`Hidden`(설정 계층이 쓴다 — `TypeSchema.h:951-957`).

### 1.2 문자열 규칙

- `DisplayName`·`Help`·`Category`·타입 범주 목록·`ElementTitle`은 NUL·제어 문자 없는 유효 UTF-8이다(`Help`만 줄바꿈 `\n`을 받는다 — 첫 줄이 짧은 설명이다, 7.3 (b)).
- 한도: `MaxDisplayNameBytes` 128, `MaxHelpBytes` 1024, 범주는 7.3 (d)(`MaxCategoryDepth` 8·`MaxCategorySegmentBytes` 64·`MaxCategoryBytes` 256), `MaxElementTitleBytes` 256.
- 기존 필드 `DisplayName`·`Category`가 받던 중간 NUL·무제한 길이는 이 규칙으로 좁힌다(하위 호환 없음 — 7.3 공통 규칙). 이스케이프 fixture(`ReflectionTestFixtures/ReflectionFixture.h` 69·88·91행)는 따옴표·역슬래시·비ASCII로 바꾸고 제어 문자는 음성 시험으로 옮긴다. 그 fixture의 노출 없는 `Category`는 `Edit`을 더하거나 뺀다(RMC3401).
- **언어:** 엔진 저장소(Core·Engine·엔진 플러그인)의 표시 문자열은 영어다(7.3 공통 규칙). 기존 정책 검사 `EnglishArtifacts`(`Programs/Rocks.Tooling.Checks/PolicyChecks.EnglishArtifacts.cs` — 주석 밖 한글 금지)가 지정자 문자열까지 막는다. 시험 모듈·시험 fixture 모듈은 제외한다.

### 1.3 현지화 키

표시 문자열은 영어 원문 그대로 블록에 둔다(코드 리터럴 매크로가 아니다). 키는 안정 ID로 만든다(EM-D9, Localization 6.2절과 rocks-ed 합의).

| 항목 | TextId |
|---|---|
| 필드·타입·enum·열거자·함수의 `DisplayName`·`Help` | `DeriveGuid("Rocks.Text.Meta.v1", [TypeId, 항목 ID, 종류])` — TypeId는 **선언한** 타입(상속 필드도 기반 타입 — 파생마다 키가 달라지지 않게), 항목 ID는 필드 ID·열거자 값·함수 ID(타입 자신이면 0), 종류는 DisplayName·Help |
| `Category` | 경로마다 하나: `DeriveGuid("Rocks.Text.Category.v1", [경로 UTF-8])` — 같은 경로는 어느 타입에서 쓰든 같은 키다 |

- 조회는 ObjectRuntime `Object/EditorDisplayText.h`에 모은다. 원문은 `…Source` 함수(`FieldDisplayNameSource`·`FieldHelpSource`·`FieldCategorySource`·`TypeDisplayNameSource`·`TypeHelpSource`·enum·열거자 — 수집기와 원문 검색이 쓴다), 화면에 보일 번역 Text는 `FieldDisplayName(declaring, field)`·`FieldHelp`·`TypeDisplayName`·`TypeHelp`·`EnumDisplayName`·`EnumHelp`·`EnumeratorDisplayName`·`EnumeratorHelp`·`CategoryText(path)`다(Localization 6.2절 "LZ5a1 구현 규칙" — LZ5a1). 표시하는 곳을 Text로 바꾸는 것은 LZ5a3이다.
- UE는 전체 경로 키를 쓴다(`Runtime/CoreUObject/Private/UObject/Field.cpp:913-931` `UObjectDisplayNames`, 938-978 `UObjectToolTips`). Rocks는 이름이 바뀌어도 번역이 남도록 안정 ID를 쓴다.

### 1.4 기본 표시 이름

`DisplayName`이 없을 때 필드·타입·함수·열거자가 같이 쓰는 규칙 하나다(7.3 (c)). UE `FName::NameToDisplayString`(`Runtime/Core/Private/UObject/UnrealNames.cpp:2724-2890`)을 그대로 옮긴다(애매하면 UE 방식 — 사용자가 UE 편집기와 같은 이름을 보게). 다른 점은 둘이다: bool 필드의 첫 `b` 떼기(UE 2752행 이후)는 하지 않는다(Rocks bool 이름은 `b` 접두를 쓰지 않는다). 원천 끝의 밑줄은 떼고 시작한다(개정 23 — Rocks private 멤버 접미 `id_`. UE 멤버 이름에는 끝 밑줄이 없어 UE는 다루지 않고, 떼지 않으면 표시 이름이 공백으로 끝난다 — `id_` → `Id`, `assetId_` → `Asset Id`). 중간 밑줄은 지금처럼 공백이다.

- 원천은 도구 이름(필드 `Name="…"`이 있으면 그것, 없으면 C++ 이름)이다. 열거자는 도구 이름에서 enum `ToolPrefix`를 뗀 것이다.
- 대문자·숫자 연속은 한 낱말로 묶는다(UE 주석 "Draw Scale 3D"). 관사·전치사 소문자 목록(UE 2830-2847행)도 같다.
- 시험은 UE 함수의 결과를 기대값으로 쓴다(4.4절 — `relativeTransform` → `Relative Transform`, `use3DSound` → `Use 3DSound`처럼 UE가 내는 그대로). 기대값 표는 UE 5.8.4 원본을 실행하지 않고 알고리즘을 손으로 따라 만든 것이므로, 표를 만들 때 각 칸의 근거 행을 적는다.

### 1.5 모듈 사이(descriptor)

MetaCompiler는 다른 모듈의 타입을 모듈 descriptor로 본다(`Programs/Rocks.MetaCompiler/ModuleDescriptor.cs` — 지금 필드 열은 `category`·`displayName`·`assetBundles`뿐, 151·420·925-930행). 편집 메타 검사는 기반 클래스 필드·함수·타입을 보므로(EM-D11):

- descriptor schema 버전을 올리고 필드·타입·enum 편집 블록 전체, 함수 flag(Pure·Static·EditorOnly)·매개변수 수·반환 형식을 싣는다.
- 이것으로 동작하는 검사: 기반 필드를 가리키는 `EnableIf`·`ShowIf`·`DisplayAfter`, 기반 클래스 함수 `Options`·`이름()`, 한 클래스 필드 전체의 범주 대소문자 검사(7.3 (d)), 부모 범주 목록 병합(7.3 (e)), `AllowedTypes` 등 타입 이름 풀기.
- CU1a 완료 조건에 "다른 모듈 기반 필드·함수 참조" 시험을 둔다.

### 1.6 MetaCompiler 입력

판정에 필요한데 지금 MetaCompiler 입력에 없는 것:

- **모듈 종류**(엔진·게임·시험): 엔진 모듈 범주 필수(RMC3403)와 영어 정책의 범위가 쓴다. 빌드(Rocks.Build)가 모듈 규칙에서 종류를 알아 MetaCompiler 인자로 넘기고 메타 증분 key에 넣는다.
- **Widget 클래스 판정**(`EditScope` 위치 — 7.3 (a)): 기반 체인에 `rocks::Widget`(`Engine/Source/Runtime/UiWidget/Public/UiWidget/Core/Widget.h:21`)이 있는 클래스다. 기반 체인은 descriptor로 안다.

### 1.7 Sparks 발급

Sparks 타입의 편집 메타(`@edit(Min: 0.05)` — [Sparks](../SparksLanguage/02-Examples.ko.md) 71행, `///` 문서 주석의 `Help` — 7.3 (b))는 Sparks 컴파일러가 블록을 만든다. MetaCompiler 검증을 거치지 않으므로:

- Sparks 컴파일러가 같은 규칙을 S 진단 코드로 검사한다(2·3장 규칙이 정본이고 RMC34xx와 대응표를 Sparks 문서에 둔다).
- 등록이 의미 규칙을 다시 본다(1.1절 — 범위 순서·단위 대상·편집 조건 표 형식).
- 편집 조건이 가리키는 함수 ID는 Sparks가 발급한 것일 수 있다 — 평가기는 FunctionId로만 부르므로 같다.
