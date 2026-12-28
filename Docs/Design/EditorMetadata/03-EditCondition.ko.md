## 3. 편집 조건

### 3.1 지정자

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `EnableIf = "식"` | `EditCondition`(815회) | 식이 거짓이면 이름·값이 비활성(체크 상자만 활성 — UiToolkit 35장 속성 행) |
| `ShowIf = "식"` | `EditCondition` + `EditConditionHides`(149회) | 식이 거짓이면 행을 숨긴다(UE `PE/DetailPropertyRow.cpp:860-865`) |
| `InlineToggle` | `InlineEditConditionToggle`(387회) | bool 필드에 붙인다. 자기 행은 숨고, 이 필드 하나만 참조하는 `EnableIf`를 가진 필드의 행에 체크 상자로 나온다(3.5절) |
| `NoInlineToggle` | `HideEditConditionToggle`(25회) | `EnableIf`가 bool 하나여도 체크 상자를 띄우지 않는다 |

`EnableIf`와 `ShowIf`는 한 필드에 함께 쓸 수 있다(숨김이 먼저다). 둘 다 2.1절 노출 필드에만 쓴다.

### 3.2 문법

UE 문법(`Editor/PropertyEditor/Private/EditConditionParser.cpp:26-41, 46-196, 747-788`)의 쓰는 부분을 받는다. 논리·비교 연산 우선순위와 `!`의 결합은 C++와 같다(EM-D6). `&`는 Flags enum 비트 시험 전용이라 결과를 비교의 피연산자로 쓸 수 없다(C++에서 `a & b == c`가 `a & (b == c)`로 묶이는 혼란을 피한다).

```
식      := 논리합
논리합  := 논리곱 ('||' 논리곱)*
논리곱  := 비트시험 ('&&' 비트시험)*
비트시험 := 비교 | 단항 '&' 단항            // Flags enum 비트 시험(결과는 bool, 비교 불가)
비교    := 단항 (('==' | '!=' | '<' | '<=' | '>' | '>=') 단항)?
단항    := '!' 단항 | 단위항
단위항  := 이름 | 함수 '(' ')' | 숫자 | 'true' | 'false' | 'null' | Enum '::' 열거자 | '(' 식 ')'
함수    := 이름 | 타입 '::' 이름
```

- **이름**은 같은 주인(필드를 가진 클래스 또는 struct)의 필드 도구 이름이다. 기반 클래스 필드를 포함한다. 중첩 경로(`a.b`)는 받지 않는다(UE와 같다 — `PE/EditConditionContext.cpp:106-149`).
- **`이름()`**은 같은 클래스(기반 포함)의 `ROCKS_FUNCTION(Pure)` 인자 없는 멤버 함수, **`타입::이름()`**은 그 타입의 static `ROCKS_FUNCTION(Pure)`이고 `bool`을 돌려준다. EditorOnly 함수는 안 된다(EM-D12). UE는 괄호 없이 쓰고 bool만 받으며 `"Class.Function"` static도 받는다(`EditConditionContext.cpp:66-94, 85-91, 220-284`). Rocks는 필드와 구분되게 괄호를 쓴다. struct 멤버의 식은 static 형식만 쓴다(주인 객체가 없다).
- **함수 이름:** `이름()`·`타입::이름()`의 이름은 함수의 C++ 이름이고, `타입`은 C++ 정규 이름(`rocks::Light`)이다 — `Options`·`AllowedTypes`와 같은 규칙이다(필드는 도구 이름이다 — 저장 식별자이고 함수·타입 이름은 코드 식별자다).
- **`Enum::열거자`**의 `Enum`은 비교 상대 필드의 enum 타입 이름(도구 이름 또는 C++ 이름), 열거자는 도구 이름이다.
- 산술(`+ - * /`)은 받지 않는다(UE는 받는다). 엔진 사용처의 조건은 비교·논리·enum·비트 시험으로 표현된다. 산술이 필요해지면 그때 더한다.

**형식 규칙**(MetaCompiler가 본다 — UE는 실행 중에야 드러난다):

| 왼쪽 | 허용 | 오른쪽 |
|---|---|---|
| bool 필드·bool 함수 | 단독, `!`, `==`·`!=` | `true`·`false`·bool 필드 |
| 정수·실수 필드 | 비교 6종 | 숫자 리터럴(필드 형식 범위 — 2.3절 값 형식)·같은 종류 숫자 필드 |
| enum 필드 | `==`·`!=` | 같은 enum의 `Enum::열거자`·같은 enum 필드 |
| Flags enum 필드 | `필드 & Enum::열거자`(0 아니면 참), 그 결과의 `!` | 같은 enum의 열거자 |
| 참조 필드(Object·Weak·Soft·Class) | `==`·`!=` | `null` |

- 최상위 식은 bool이어야 한다. 그 밖의 조합은 오류다.
- 대상 필드는 Transient·EditorOnly여도 된다(블록과 평가기가 편집 데이터 빌드에만 있으므로 EditorOnly 필드도 늘 있다).
- 컨테이너 원소 필드의 식은 컨테이너를 가진 주인 기준으로 평가한다(UE `EditConditionContext.cpp:150-182`).

### 3.3 컴파일 형식

MetaCompiler가 식을 후위 연산 표로 생성한다. 편집기에는 식 파서가 없다.

```cpp
enum class EditConditionOpCode : uint8 {
    LoadField,     // operand = 필드 ID(주인 스키마에서 찾는다)
    CallFunction,  // operand = FunctionId(Pure·인자 없음·bool, static이면 대상 없이 부른다)
    PushBool, PushInt, PushUInt, PushFloat, PushEnum, PushNull,
    Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual,
    BitTest, Not, And, Or,
};

struct EditConditionOp {
    EditConditionOpCode code;
    Guid field{};          // LoadField
    Guid function{};       // CallFunction(FunctionId)
    TypeId functionType{}; // CallFunction 조회 시작 타입(멤버 함수는 필드를 선언한 타입, static은 Type::의 Type — CU1c2)
    bool staticCall = false;
    EditNumber number{};   // PushInt·PushUInt·PushFloat·PushEnum(값은 int64)
    bool boolean = false;  // PushBool
};

struct EditConditionProgram {
    Span<const EditConditionOp> ops{};
    Span<const char> text{};   // 원문(진단·tooltip "Enabled when …")
};
```

- 필드는 ID로 가리킨다(이름 바꿈에 안전). `And`·`Or`는 단락 평가하지 않는다 — 식에 부수 효과가 없다(함수는 `Pure`).
- 표 길이 상한 `MaxEditConditionOps`(64), 원문 상한 `MaxEditConditionBytes`(256).

### 3.4 평가

`ObjectRuntime`에 평가기 하나를 둔다(`#if ROCKS_WITH_EDITOR_DATA`):

```cpp
// owner(클래스 객체 또는 struct 값 + 스키마)에서 program을 평가한다. 결과 Indeterminate는 여러
// 대상의 값이 갈릴 때다. 오류는 평가 실패(필드를 읽지 못함·함수 실패)다.
enum class EditConditionResult : uint8 { False, True, Indeterminate };
Result<EditConditionResult> EvaluateEditCondition(const EditConditionTarget&, const EditConditionProgram&) noexcept;
```

- **여러 대상:** 대상마다 평가해 모두 같으면 그 값, 갈리면 `Indeterminate`다.
  - `EnableIf`가 `Indeterminate`면 편집 가능으로 보이고 인라인 체크 상자를 "섞임"으로 그린다. 섞임에서 누르면 모든 대상의 bool을 true로 쓴다. UE `ToggleEditConditionState`(`PropertyNode.cpp:1617-1625`)는 누적 AND를 대상마다 그 자리에서 뒤집어 써서 [참, 거짓]이 [거짓, 참]처럼 섞임으로 남을 수 있다 — 따라 하지 않는다(UiToolkit 35.12절, rocks-51 확인).
  - `ShowIf`가 `Indeterminate`면 보인다.
  - UE는 필드 값이 갈리면 결과가 정해지지 않아 편집 가능으로 보고(`EditConditionContext.cpp:318-326`, `PropertyNode.cpp:1542-1554`), 함수는 대상마다 AND한다(`EditConditionContext.cpp:252-276`). Rocks는 필드·함수 모두 위 규칙 하나다.
  - 소비처: UiToolkit 35.12절 `PropertyGridItem::editConditionToggle`은 `Optional<CheckState>`다(세 상태 — b91b5685c). 섞임이면 이름·값은 편집 가능이고 누르면 `OnEditConditionChanged(key, true)`다.
- **실패:** `EnableIf`는 편집 가능, `ShowIf`는 보임으로 보되 Error 로그(필드 경로·원문·원인)를 남긴다(EM-D7 — 같은 필드·원인은 한 번). 형식 검사를 지난 표라 실패는 계약 위반(스키마 불일치·함수 오류)뿐이다.
- 평가 시점은 소비처가 정한다(UiToolkit 35장 `UpdateItemStates` — UE도 프레임마다 묻는다).

#### 3.4.1 평가 대상과 API(CU1c2)

```cpp
// 식을 가진 필드의 주인 하나다. 클래스 필드면 target이 객체이고 ownerPath는 비어 있다. struct 멤버면
// ownerPath가 target에서 그 struct 값까지의 경로다(객체 안 struct 필드·컨테이너 원소), 또는 target이
// 분리된 struct 값(PathTarget::Value)이고 ownerPath가 비어 있다.
struct EditConditionOwner {
    PathTarget target;
    PropertyPath ownerPath{};
};

struct EditConditionTarget {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    TypeRegistry* types = nullptr;        // CallFunction 조회(FindFunction(functionType, function))
    Allocator* allocator = nullptr;       // 읽기 값·호출 frame
    Span<const EditConditionOwner> owners{};
    TypeId ownerType{};                   // 필드를 선언한 타입(진단)
    Guid field{};                         // 식을 가진 필드(진단·로그 한 번 판정)
    StringView fieldPath{};               // 로그에 적을 필드 경로(비면 필드 ID)
};
```

- 필드는 `PathRead(registry, access, target, ownerPath + 필드 단계)`로 읽는다. 경로 단계 한도(`MaxPropertyPathSteps`)를 넘으면 InvalidArgument다.
- 멤버 함수는 주인이 객체일 때만 부른다(`Invoke(…, handle)`). struct 주인에 멤버 호출 표가 오면 계약 위반(InvalidArgument)이다 — MetaCompiler가 거부한 형식이다.
- 값 비교: 부호 있는 정수·enum은 int64, 부호 없는 정수는 uint64, 실수는 double(Float32는 float를 넓힌 값)로 비교한다. `BitTest`는 두 값의 비트 AND가 0이 아니면 참이다. 참조 `null` 비교는 Object는 handle, Weak는 handle이 비었거나 대상이 이미 소멸했는지(`Resolve`가 StaleHandle·Destroyed — UE가 해석한 포인터로 보는 것과 같다), Class는 TypeId, Soft는 asset ID와 경로가 모두 비었는지다.
- 실패의 Error 로그는 (필드, 표, 오류 코드)마다 프로세스에서 한 번이다(표는 EnableIf·ShowIf를 가른다 — 등록 블록의 표 주소). 로그는 호출자가 준 필드 경로(`EditConditionTarget::fieldPath`, 비면 필드 ID)와 원문·원인을 적는다(고정 크기 표 — 가득 차면 더 적지 않고 로그 시스템의 rate limit에 맡긴다). 로그 카테고리는 `Object.EditCondition`이다.

### 3.5 인라인 토글

- 대상 필드 F의 `EnableIf`가 참조하는 이름이 bool 필드 B 하나뿐이고(`B`·`!B`·`B == false` 등 — UE `GetSingleBoolProperty`도 bool 토큰 하나뿐인 어떤 식이든 받는다, `EditConditionContext.cpp:29-64`) B에 `InlineToggle`이 있으면, B의 행은 숨고 F의 행에 체크 상자가 나온다. 체크 상자는 식의 값을 보이고, 누르면 B를 뒤집는다(편집 Transaction 하나 — `PropertyNode.cpp:1556-1705`).
- B는 `Edit`이어야 한다(UE도 토글 대상 bool에 `CPF_Edit`를 요구한다 — `PropertyNode.cpp:1576-1601`).
- `InlineToggle` bool을 참조하는 `EnableIf`가 하나도 없으면 오류다(보이지 않는 필드가 된다). 판정 범위는 B를 선언한 타입(기반 포함)이다 — 기반 클래스의 토글 bool을 파생 클래스 필드만 쓰면 기반 클래스만 놓고 보면 숨은 필드라 기반 선언에서 오류다(UE는 받지만 기반 클래스 Inspector에서 편집할 곳이 사라진다). 둘 이상의 필드가 같은 B를 쓰면 각 행에 체크 상자가 나온다.
- `InlineToggle`은 bool 필드에만, `EditScope`는 대상 필드와 같아야 한다(위치가 다르면 체크 상자를 누를 수 없는 문맥이 생긴다).
- UE의 레거시 동작(편집 불가 bool이 메타 없이도 토글을 띄움 — `PropertyNode.cpp:39-44, 1576-1586`)은 두지 않는다.

### 3.6 MetaCompiler 판정 세부(CU1c1)

3.2절 표를 구현할 때 정한 것이다.

- **비교의 피연산자는 원자다.** 필드·함수 호출·리터럴(괄호로 감싼 원자 포함)만 비교 양쪽에 온다. `(a && b) == c`는 오류다(RMC3412). 리터럴은 어느 쪽에 와도 되지만 양쪽이 모두 리터럴이면 오류다(상수 식).
- **숫자 비교:** 정수 필드와 실수 리터럴(`1.5`)은 오류다. 정수 리터럴은 필드 형식 범위 안이어야 한다(2.3절 `FitsInteger`와 같다). `Float32` 필드와 비교하는 리터럴은 float로 반올림한 값이다(2.3절 범위 한정자와 같은 규칙 — `x > 0.1`이 `x = 0.1f`에서 참이 되지 않게). 두 숫자 필드는 같은 분류(부호 있는 정수·부호 없는 정수·실수)여야 한다.
- **열거자 이름 토큰:** `::` 뒤는 `[A-Za-z0-9_]+`를 이름으로 읽는다(숫자로 시작하는 열거자 도구 이름 `8BitData` — `Specifiers.IsEnumToolName`이 받는다). 열거자는 도구 이름(ToolPrefix 없이)으로만 찾는다.
- **enum 리터럴의 타입 이름**은 상대 필드 enum의 도구 이름, C++ 정규 이름(`rocks::LightMode`), 한정하지 않은 C++ 이름(`LightMode`) 셋 중 하나다. Flags enum은 `&`만 받는다(`==`는 오류). 값이 0인 열거자와의 비트 시험은 늘 거짓이라 오류다.
- **대상 필드:** 컨테이너(배열·Map·Set·Optional·정적 배열)·struct·문자열 필드는 식에 쓸 수 없다. 자기 자신을 가리키는 식은 오류다(RMC3411 — 거짓이 되면 다시 켤 수 없다).
- **`NoInlineToggle`**은 `EnableIf`가 있는 필드에만 쓴다. 그 행에는 `InlineToggle` bool의 체크 상자가 없다. 같은 bool 하나만 가리키는 다른 필드가 체크 상자를 보이면 함께 쓸 수 있다(UE `HideEditConditionToggle` — Flatten 목표 높이와 그 격자 설정). `InlineToggle` bool을 보이는 필드가 하나도 없으면 편집할 곳이 없으므로 오류다(RMC3413, bool 자리에 난다). `EditScope`가 맞아야 하는 규칙은 체크 상자를 보이는 필드에만 있다.
- **`InlineToggle` bool 자신**에는 `EnableIf`·`ShowIf`를 쓸 수 없다(행이 숨으므로 뜻이 없다 — RMC3413).
- **상속 필드:** 식은 필드를 선언한 타입(기반 포함) 기준으로 푼다. 파생 모듈은 descriptor의 원문(`editor.enableIf`·`showIf` — descriptor 18)을 같은 규칙으로 다시 컴파일해 같은 표를 낸다(필드·함수·열거자 ID와 값은 descriptor에서 온다).
- **원문 한도:** 256 byte(`MaxEditConditionBytes`), 제어 문자 없음. 넘으면 RMC3410이다. 표 길이 64 초과는 RMC3412다.
