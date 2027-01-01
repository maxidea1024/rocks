## 3. 원칙: 표시 문구는 Text

### 3.1 자리별 규칙

화면에 보일 문구를 담는 자리는 모두 `Text`다(LR2, 사용자 결정 LD3).

| 자리 | 규칙 | 예 |
|---|---|---|
| 함수 인자 | 표시 문구는 `const Text&` | `MenuBuilder::AddEntry(const Text& label, ...)`, `Element::SetToolTipFactory(..., const Text& description)` |
| 반환값 | 표시 문구를 돌려주면 `const Text&` 또는 `Text` | `PanelRegistry::DisplayName(index) -> const Text&` |
| 구조체·Desc 필드 | `Text` | `PanelDesc::displayName`, `MenuAction::toolTip` |
| 클래스 멤버 | `Text` | `TextLabel`이 문구를 `Text`로 보관(9.2절) |
| 리플렉션 필드 | 사람에게 보일 문구는 `Text`, 식별용은 `Name`·`String` | `Text displayName;` 대 `Name itemId;` |

`StringView`·`String`은 번역하지 않는 문자열(2.3절)에만 쓴다.

### 3.2 푸는 곳은 한 곳

- `Text`를 문자열로 바꾸는 일은 그리기 직전, 표시 글자를 쥔 요소가 그 창의 문맥으로 푸는 자리(`TextLabel::BindText`, 레이블이 아닌 요소는 `Element::ResolveDisplayText` — 9.2b절)에서만 한다. 창 제목·접근성 이름처럼 OS에 넘기는 문구는 넘기는 그 자리(UiWindowHost, 접근성 질의)에서 푼다.
- 중간 계층이 미리 풀어 `String`을 넘기지 않는다. 미리 푼 문자열은 언어를 바꿔도 바뀌지 않는다(LR6 위반). 지금 셸의 `ResolveLocalizedText` → `String` 방식(RocksStrata 16.13절), `PanelRegistry`가 등록 때 푸는 방식, `ProgressHub`가 빈 snapshot으로 미리 푸는 방식은 없앤다(LZ2·LZ3).
- 문구가 아닌 목적(검색 색인, 정렬 키, 클립보드 복사)에 풀어 쓰는 일은 허용한다. 그 결과는 다시 표시 자리로 넘기지 않는다.

### 3.3 암묵 변환 없음

- `StringView`·`String` → `Text` 암묵 변환은 없다. 들어갈 때 셋 중 하나를 고른다: `Loc`(번역 대상), `Invariant`(번역하지 않는 고정 문구), `Text::FromValue(값)`(실행 중 값).
- `Text` → `StringView` 변환도 없다. 지금 [문자열과 텍스트](../../Implementation/StringAndText.ko.md) 34행 규칙(일반 String에서 Text로의 암묵 변환 없음)을 양방향으로 지킨다.
- `TextLiteral` → `Text`는 암묵 변환이다(4.4절 — intern). 그래서 `AddEntry(Loc(...), ...)`가 바로 된다.

### 3.4 편집 중 문자열

입력 상자가 타이핑을 받는 동안의 버퍼는 `String`이다. 확정하면 `Text`가 된다(UiToolkit 3장 표시 문자열 행과 같다). 에셋의 `Text` 필드를 편집할 때 id 발급은 6.4절이다.

### 3.5 정책 검사

`Rocks.Tooling.Checks`에 셋을 더한다(LZ2).

- **LP1 UI 모듈의 문자열 인자.** UI 모듈(UiCore·UiFramework·UiWidget·UiWindowHost·ConsoleUi·GameConsole·ToolElements·EditorFramework, 그리고 이 모듈들에 공개 의존하는 Editor 모듈)의 공개 헤더에서 함수 인자·필드·반환값이 `StringView`·`String`·`const char*`이면 기본이 오류다. 메시지는 영어로 "display text in UI modules must be rocks::Text; use Loc, Invariant or Text::FromValue (Docs/Design/Localization 3.5절)". 표시용이 아닌 것(스타일 이름 `FindStyle(StringView name, ...)`, 식별자, 경로, 로그 카테고리)은 허용 목록 파일(`Programs/Rocks.Tooling.Checks/LocalizationAllowList.json5` — 심볼, 인자 이름, 이유)에 둔다. 이름으로 판정하던 첫 안(인자 이름이 `label`·`title`…이면 오류)은 로그·진단 API를 잘못 잡고 `heading`·`description` 같은 이름을 놓쳐 버렸다.
- **LP2 리플렉션 필드.** `Engine/Source/Runtime`의 Engine 층 모듈과 게임 프로젝트 모듈(Core 층과 시험 전용 모듈 제외)에서 `ROCKS_PROPERTY`가 붙은 `String` 필드는 경고다. 사람에게 보일 문구면 `Text`로, 아니면 허용 목록에 이유와 함께 둔다. 시험 전용 모듈(규칙의 `TestOnly` 선언 — `Docs/Design/BuildTargets` 3.3절 BD62)과 모듈 `Tests/`는 대상이 아니다.
- **LP3 `FromValue`와 고정 문자열.** `Text::FromValue`의 인자가 문자열 리터럴이거나 같은 파일의 문자열 상수(`constexpr StringView`·`const char*` 이름 있는 상수)이면 오류다. 고정 문구는 `Loc`(번역) 또는 `Invariant`(번역 안 함)로 쓴다. LZ1에서 기계적으로 바꾼 `Text::Invariant` → `FromValue` 자리(ColorPicker의 `HexErrorText` 같은 상수 문구)가 번역되지 않은 채 남지 않게 하려는 것이다. LZ2는 LZ1의 바꾼 자리 목록을 하나씩 검토해 `Loc`·`Invariant`·실행 중 값으로 가른다.
- LP1·LP2를 켜기 전(LZ2 착수 때) 위반 수를 재서 단계 기록에 남기고, 허용 목록 크기를 보고 범위를 조정한다.
- **검사 방식(LZ2d6).** 세 규칙 모두 `Rocks.Tooling.Checks`의 lexical 검사다(주석·리터럴을 지운 글로 선언을 나눈다 — 형식 해석이 아니다).
  - LP1 대상은 모듈 `Public/` 아래 헤더의 이름공간 범위 함수와 class·struct의 public·protected 멤버(함수 인자·반환값·데이터 멤버)다. private 멤버, 감싼 형식의 private 구역에 선언된 중첩 형식의 멤버, 클래스 밖 멤버 정의(`Type::Name(...)` — 선언 자리가 따로 있다), 함수 본문, 초기화 식, 정적 데이터 멤버·이름공간 범위 변수는 보지 않는다. 형식 등록 매크로(`ROCKS_UI_ELEMENT`·`ROCKS_UI_DRAG_OPERATION`)는 `private:`으로 끝나므로 그 뒤 멤버는 private이다. 선언 앞의 template·requires 절·attribute·alignas·대문자 매크로(괄호 인자 포함)는 건너뛰고, 명시적 특수화(`Hash<Key>`)와 클래스 밖 중첩 형식 정의(`Outer::Inner`)도 형식 스코프로 연다. 해석하지 못한 `{` 머리(괄호가 닫혔는데 뒤를 모르는 것, 읽지 못한 class·struct 머리)는 뒤 선언이 조용히 빠지지 않게 그 줄을 보고한다(LP1 헤더는 실패, LP2 헤더는 경고). 형식은 `StringView`·`String`(const·참조 포함)·`const char*`이고 `Span`·`Array`의 원소는 대상이 아니다. "공개 의존하는 Editor 모듈"은 `Engine/Source/Editor` 모듈 중 Build.cs의 `PublicDependencies`가 UI 모듈(또는 그런 Editor 모듈)을 가진 것이다(LZ2d6 때 Inspector 하나).
  - 허용 목록 `LocalizationAllowList.json5`는 `ui`(LP1)·`properties`(LP2) 두 배열이다. 항목은 `symbol`(이름공간을 뺀 형식 경로 — 함수는 `TextLabel::SetFontFamily`, 필드는 둘러싼 형식 `XYChart::Args`), `name`(인자 이름, 이름 없는 인자는 `#<순번>`, 필드 이름, 반환값은 `return`), `reason`이다. 같은 심볼의 overload는 한 항목이 덮는다. 어느 자리에도 쓰이지 않는 항목은 오류다(목록이 실제 코드와 어긋나지 않게). 항목이 객체가 아니거나 값이 문자열이 아니거나 비었거나, reason이 안내 메시지의 자리표시(`<why it is not display text>`)이거나, 중복이면 그 줄의 오류다. 문법 오류·모르는 키·배열 빠짐은 목록 전체가 무효라 목록 오류만 보고한다(모든 자리가 실패로 쏟아지지 않게). 실패 메시지는 붙여 넣을 항목을 그대로 주고, 목록은 정렬해 둔다(병합 충돌을 줄인다).
  - LP1을 켤 때 있던 자리는 허용 목록에 기준선으로 넣는다. 이유는 이름으로 가른 범주(식별자·스타일 이름·출력 인자·경로·markup 원문·로그 범주)이고, 가르지 못한 것은 "baseline (LZ2d6): existing API before LP1; reclassify or move to Text when the API changes"다. 새 자리는 오류다.
  - LP2는 실패가 아니라 `warning:` 줄로 보인다(policy 종료 코드에 영향 없음). 허용 목록 항목은 경고를 끈다. LP2 대상은 `Engine/Source/Runtime`과 `Templates/*/Source`이다. LP1이 보는 헤더의 public 필드는 LP1 항목이 덮으므로 LP2로 다시 보지 않는다.
  - LP3 대상은 엔진 소유 소스(`Core`·`Engine`·`Programs`·`Templates`)에서 시험 소스(모듈 `Tests/`·템플릿 모듈의 `Tests/`), 시험 전용 모듈(`TestOnly` 선언), 벤치·시험 프로그램(`Programs/*Bench`·`Programs/*Tests`)을 뺀 곳이다. 인자가 문자열 리터럴(접두어 `u8`·raw 포함)이나 `StringView(리터럴)`·`StringView{리터럴}`이거나, 인자 전체가 같은 파일에서 리터럴로 초기화한 문자열 상수(`constexpr`·`const`의 `StringView`·`const char*`·`char[]`, `=`·중괄호 초기화) 이름 하나이면 오류다. 실행 중 값으로 초기화한 const 지역 변수와 괄호 안 선언(기본 인자)은 상수가 아니다. 빈 값 `FromValue(StringView())`는 대상이 아니다.
- 시험 전용 헤더 `Localization/Tests/TextAllocatorOverride.h`는 시험 모듈만 include할 수 있다(4.8절).
- `text-check`(7.4절)는 CI에서 돈다. 정책 검사가 아니라 번역 데이터와 문구 검사다.
