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

### 3.5 인라인 토글

- 대상 필드 F의 `EnableIf`가 참조하는 이름이 bool 필드 B 하나뿐이고(`B`·`!B`·`B == false` 등 — UE `GetSingleBoolProperty`도 bool 토큰 하나뿐인 어떤 식이든 받는다, `EditConditionContext.cpp:29-64`) B에 `InlineToggle`이 있으면, B의 행은 숨고 F의 행에 체크 상자가 나온다. 체크 상자는 식의 값을 보이고, 누르면 B를 뒤집는다(편집 Transaction 하나 — `PropertyNode.cpp:1556-1705`).
- B는 `Edit`이어야 한다(UE도 토글 대상 bool에 `CPF_Edit`를 요구한다 — `PropertyNode.cpp:1576-1601`).
- `InlineToggle` bool을 참조하는 `EnableIf`가 하나도 없으면 오류다(보이지 않는 필드가 된다). 둘 이상의 필드가 같은 B를 쓰면 각 행에 체크 상자가 나온다.
- `InlineToggle`은 bool 필드에만, `EditScope`는 대상 필드와 같아야 한다(위치가 다르면 체크 상자를 누를 수 없는 문맥이 생긴다).
- UE의 레거시 동작(편집 불가 bool이 메타 없이도 토글을 띄움 — `PropertyNode.cpp:39-44, 1576-1586`)은 두지 않는다.
