# Sparks 도구 — LC8f 편집 기능

[목차](README.ko.md)

## 11. LC8f 설계(개정 12)

### 11.1 나눔

- **LC8f1** 위치 질의 공용·hover·정의 이동·서식, **LC8f2** 자동완성(멤버·`on`·attribute·import 경로·이름 범위·Unity 별칭·core 숨김), **LC8f3** 빠른 수정(진단 코드별 편집 — 착수 때 대상 코드 표를 이 절에 개정으로 정한다). 단계마다 구현·시험·리뷰어 1명·커밋. 리터럴 인자 자동완성(태그·에셋 경로 — SL 13절)은 사전이 생기는 EI로 미룬다(컴파일러에 태그·에셋 사전이 아직 없다 — 같은 사전 원칙(T13)을 지키려면 검증과 같은 사전이 먼저다).
- 요청은 마지막 분석 결과(10.4절)를 쓴다. 자동완성만 구멍을 넣은 snapshot을 한 번 더 컴파일한다(11.6절).

### 11.2 위치 질의 공용(LC8f1)

- **LSP 위치 → byte 위치(`LspOffsetOf`):** 줄(0부터)이 줄 수 이상이면 파일 끝, 열은 줄 처음(1줄은 BOM 뒤)부터 UTF-16 code unit을 세어 가는 byte 위치, 열이 줄 끝을 넘으면 줄 끝(LF 앞, CRLF면 CR 앞 — 외톨이 CR은 lexer처럼 줄 안의 글자로 1), 서로게이트 쌍 가운데면 그 글자의 시작. 잘못된 UTF-8 byte는 1(10.6절과 같은 규칙 — 왕복이 맞는다).
- **커서의 이름(`LspNameAt`):** 모듈 토큰 중 `begin ≤ 위치 < end`인 식별자 토큰, 없으면 `end == 위치`인 식별자 토큰(방금 친 이름 끝). 그 토큰을 가진 노드를 의미 강조와 같은 규칙으로 심볼에 잇는다: `Name`·`Identifier`·`Member`는 `NodeSymbol`, `Type`·기반 `Path`의 마지막 이름은 그 타입의 심볼(이름 노드에 심볼이 없을 때), import 경로의 이름은 그 경로가 가리키는 모듈. 의미 강조의 노드 → 심볼 규칙과 한 함수로 쓴다(두 곳이 어긋나지 않게).
- 문서는 열린 문서·작업 공간 모듈만(10.7절과 같은 URI → 모듈 대응). 그 밖은 결과 없음(`null`).

### 11.3 hover(LC8f1)

- `textDocument/hover` → `{ contents: { kind: "markdown", value }, range }`(range는 이름 토큰) 또는 `null`(이름 없음·심볼 없음).
- value = ```` ```sparks ```` 코드 블록 한 줄(선언 모양) + 문서 주석(있으면 빈 줄 뒤) + 선언 위치 한 줄(엔진은 schema 파일·줄, 사용자는 `모듈 경로:줄`). 선언 모양(종류별):

| 종류 | 모양 |
|---|---|
| class·struct·enum·interface | `class Speaker : ScriptableComponent`(기반 전부), `struct Point`, `enum Mood`, `interface Greeter` |
| field·엔진 field·언어 field | `var Speaker.Volume: int`, `let …`(읽기 전용 — 엔진은 schema `access: readWrite`가 아니면), 엔진은 `let Rocks.Component.Owner: Actor` |
| fn·method·interface 메서드·엔진 함수 | `async fn Speaker.Wait(seconds: float)`, `fn Top(p: Point): int` — 매개변수는 선언의 매개변수 목록에서(버린 매개변수는 `_`), 엔진은 schema 이름, 언어 함수는 이름 없이 타입만(`fn Log.Info(string)`) |
| event | `event Speaker.Spoke(word: int)` |
| enum case | `Mood.Calm` |
| const | `const Limit: int` |
| 매개변수·지역 | `param word: int`, `let total: int`(타입을 쓰지 않은 지역은 초기값 식의 타입 — 추론 타입 표시, SL 13절 L2) |
| import 별칭·모듈 | `import Lib`(모듈 import 경로) |
| 내장·prelude 타입·값·문맥 이름·RPC 접두 | `type int`, `type Array<T>`, `Log`, `World: Rocks.World`, `Server` |

- 타입 표기는 `AppendTypeText`(정규 표기 — 사용자 타입은 `패키지:모듈.이름`이 아니라 짧은 이름으로: hover는 읽는 글이라 타입 심볼 이름을 쓴다; 타입 인자·`?`는 그대로).
- 문서 주석: 선언 노드의 `Doc`(DocComment — 토큰마다 `///` 한 줄)에서 `///`와 그 뒤 공백 하나를 뗀 줄들. 엔진 schema에는 문서가 없다(schema `doc` 칸은 EI).
- attribute 인자(개정 33): 짧은 이름과 이름 지정 인자의 이름 위에서는 `@net(OwnerOnly)`처럼 자리를 보이고 그 뜻 한 줄을 쓴다(완성의 detail과 같은 글). `Validate:`의 함수 이름은 그 메서드의 hover에 거짓을 돌려주면 연결이 끊긴다는 설명을 더하고, 정의 이동은 그 메서드로 간다.

### 11.4 정의 이동(LC8f1)

- `textDocument/definition` → `Location`(uri·range) 또는 `null`. 사용자 심볼은 그 모듈 파일(열린 문서면 그 URI, 아니면 서버가 만든 URI)의 이름 노드 토큰 범위, 엔진 심볼은 schema 파일의 그 항목 `name` 값 범위(`SchemaType`·`SchemaField`·`SchemaFunction`·`SchemaEvent`·`SchemaCase`의 span — 엔진 enum case 포함), import 경로의 이름(경로 앞부분 이름도 — `import Combat.Score`의 `Combat`)·별칭은 대상 모듈 파일의 0:0–0:0, 언어·prelude·문맥 이름은 `null`.

### 11.5 서식(LC8f1)

- `textDocument/formatting` → 열린 문서 내용을 `FormatSource`(LC8c — 단일 공식 서식, `options`는 받고 무시)로 서식한다. 바뀌면 TextEdit 하나(0:0 → 문서 끝, 새 원문 전체 — BOM은 위치 밖이라 범위에 들지 않는다), BOM 뒤 내용이 서식과 같으면 `[]`, 어휘·구문 진단이 있으면 `[]`(서식하지 않는다 — 진단은 이미 발행했다), 열린 문서가 아니면 `null`. 줄 끝은 LF로 바뀐다(formatter 규칙 — CRLF 문서도 LF가 된다). `.spark`가 아닌 문서(manifest·schema)는 `null`.
- capabilities에 `hoverProvider`·`definitionProvider`·`documentFormattingProvider: true`를 더한다.

### 11.6 자동완성(LC8f2)

- `textDocument/completion`(trigger 글자 `.`·`@`) → `CompletionList { isIncomplete, items }`. 열린 문서만(아니면 빈 목록). 커서가 주석·문자열 안이면 빈 목록이다. 단 검증 리터럴 `Tag`·`Action`·`CVar`의 이름 문자열 안은 리터럴 사전 후보다(ScriptRuntime 24장 28.8절 h3-D1·D2 — `textEdit`로 문자열 내용을 바꾼다).
- **구멍 snapshot:** 문서 내용의 커서 자리에 구멍 식별자(`SparksCompletionHole`)를 넣은 내용으로 작업 공간을 한 번 컴파일한다 — 깨진 원문(`x.|`)에서도 받는 쪽 식이 완결되어 타입이 정해진다. 입력 중인 접두(커서 앞 식별자 글자)는 그대로 두고 그 뒤에 넣는다(`x.Vo|` → `x.VoSparksCompletionHole`). 결과의 노드는 구멍 토큰으로 찾는다.
- **자리(앞 토큰으로 정한다):**
  - 멤버 `식.|`: 구멍을 가진 `Member` 노드의 객체 — 값이면 `ExpressionType`(선택 타입은 그 안의 타입)의 멤버(class·struct·엔진·언어 타입과 기반 체인 — `owner`가 체인의 타입인 field·method·event·언어 멤버·엔진 멤버), 타입 이름이면 정적 멤버(enum case·static 함수·상수), import 별칭이면 그 모듈의 최상위 선언. 객체가 `base`이면(ScriptRuntime 41장 33.8.3) 구멍을 담은 가장 안쪽 함수가 class의 `override fn F`일 때만 기반 사슬의 같은 이름 멤버 F 하나다. 기반 구현이 없는 추상 엔진 함수는 내지 않는다. 다른 함수·handler·`base?.`·다른 자리는 후보가 없다(컴파일러는 S0327).
  - `on |`(SL 3.12절 — 구간 하나는 hook이라 자기 이벤트는 후보가 아니다): hook(컴파일러 hook 목록 — `Tick(dt: float)` 같은 매개변수 모양을 detail로), 경로 첫 구간이 될 필드, Actor 파생이면 `this`, `World`. 수명 class가 아니면 빈 목록. `on F.|`: F가 `Changed` 있는 필드면 `Changed`, F의 타입이 객체면 그 이벤트(Sparks·엔진·확장)와 `Changed` 있는 필드(`F.G.Changed`), 원소가 객체인 `Array<T>`면 T의 이벤트, 그 밖은 그 타입의 언어 이벤트. `on F.G.|`: G가 `Changed` 있는 필드면 `Changed`만. 구간 넷 이상은 빈 목록. `on this.|`: Actor 파생 class의 엔진 이벤트와 확장 이벤트(Sparks `event`·필드는 아니다). `on World.|`: World 이벤트와 World 확장 이벤트.
  - 표준 복제 컨테이너 필드(SL 14.5절) 뒤의 `on Items.|`·`on F.Items.|`: `Changed`와 그 타입의 원소 이벤트(`ItemAdded` 등 — 컴파일러 공개 표 `ElementEventAt`). `NetSet`에는 `ItemChanged`가 없다. detail은 `event ItemAdded`다.
  - `emit |`: 이 class가 선언한 이벤트(기반의 이벤트는 S0811), Actor 파생이면 `this`, 발행 대상이 될 이름(타입이 `?` 없는 Actor 파생·World인 지역·매개변수·필드). `emit this.|`·`emit t.|`: 그 대상의 확장 이벤트.
  - `@|`: 컴파일러 attribute 목록.
  - `@이름(|)`(개정 33): 그 attribute의 인자 목록(컴파일러 공개 표 `LanguageAttributeArguments`) 가운데 앞에 쓴 인자 뒤에 올 수 있는 것 — 지난 자리와 이미 쓴 이름, 첫 인자가 맞지 않는 것(`@rpc(Server, |)`의 `SkipOwner`), 함께 쓸 수 없는 것(`@net(Predicted, |)`의 `Group:`)은 뺀다. 자리는 토큰으로 정하므로 뒤에 멤버를 아직 쓰지 않았어도 낸다. 이름 지정 인자를 쓴 뒤에는 이름 지정 인자만 낸다. core 패키지에는 full 전용 인자(`Predicted`)를 내지 않는다. `Validate: |`는 자기 class 사슬의 `async`가 아닌 `bool` 반환 함수다. 다른 이름 지정 인자의 값 자리는 이름 범위 후보다.
  - `import |`·`import A.|`: 같은 패키지와 의존 패키지 모듈의 import 경로에서 다음 segment.
  - 그 밖(식·문장 자리): 보이는 지역·매개변수(같은 함수, 커서 앞 선언, 선언 노드의 부모 범위가 커서를 담음 — 블록 범위 근사), 자기 class 멤버와 기반 체인, 모듈 최상위 선언, import 별칭과 import한 모듈의 최상위 선언, prelude 타입·값, 문맥 이름, 엔진 타입, 키워드(컴파일러 키워드 목록). 타입 자리(앞 토큰이 `:`·`<`·`->`가 아닌 `as?` 뒤)는 타입만. 기반 목록(SL 3.9절)의 첫 자리는 `scriptExtensible`인 엔진 object·asset과 Sparks `open class`(선언 중인 class 자신은 아니다), 뒤 자리는 interface다.
- **컴파일러 공개 목록(새 공개 헤더 `SparksCompiler/LanguageCatalog.h`):** hook(이름·매개변수 모양·full 전용), attribute(이름·full 전용), 키워드(이름·full 전용 — `interface`·`open`). 컴파일러 검사가 쓰는 표를 그대로 내보낸다(사본 표를 두지 않는다).
- **core 숨김:** core 패키지 모듈에서는 full 전용 hook(`Validate`)·attribute(SL 1.3절 full 목록)·키워드와 `Class` prelude 타입, Sparks class·interface를 기반 목록 후보에서 뺀다(S1113과 같은 규칙).
- **Unity 별칭:** `Update`→`Tick`, `FixedUpdate`→`FixedTick`, `LateUpdate`→`LateTick`, `OnEnable`→`Enable`(그리고 Unity에 같은 이름이 있는 hook — `OnDisable`·`OnDestroy`·`OnTriggerEnter`·`OnTriggerExit`·`OnCollisionEnter`·`OnCollisionExit`·`OnValidate`), `GetComponent`→`Find`(엔진 함수 후보만) — Rocks 이름이 후보일 때 같은 항목을 하나 더 낸다(label은 Rocks 이름, `filterText`는 Unity 이름, detail `Unity: Update`). 표는 컴파일러 공개 목록(`UnityAliases`)이며 수명 클래스 멤버 이름 진단(`HookForMemberName`)도 같은 표를 쓴다.
- **항목:** `label`, `kind`(LSP CompletionItemKind — class 7·struct 22·enum 13·enumMember 20·interface 8·function 3·method 2·field 5·property 10·event 23·variable 6·constant 21·module 9·keyword 14·typeParameter 25), `detail`(hover의 선언 모양 한 줄), `sortText`(가까움 순위 숫자 + 이름: 지역·매개변수 0, 멤버 1, 모듈 2, import 3, prelude·문맥 4, 엔진 타입 5, 키워드 6). 접두(ASCII 대소문자 무시 — Unity 별칭 항목은 Unity 이름으로)로 서버가 거르고, label·kind·filterText가 같은 것은 순위와 무관하게 하나만(가까운 순위, 같으면 기반 체인에서 가까운 것), 상한 `MaxLspCompletionItems`(1,000 — 넘으면 `isIncomplete: true`).
- capabilities `completionProvider: { triggerCharacters: [".", "@", "\""] }`(`"`는 리터럴 인자 — 개정 20).
- **detail(심볼이 아닌 항목):** hook `on Tick(dt: float)`, attribute `@edit`, attribute 인자는 뜻 한 줄(개정 33), 키워드 `keyword`, import segment `import Tools.Kit`, `Changed`는 `event Changed`, Unity 별칭 `Unity: Update`. kind는 hook 3(function)·attribute 14(keyword)·짧은 이름 인자 20(enumMember)·이름 지정 인자 10(property)·segment 9(module). attribute 인자의 순위는 1이다.

### 11.7 빠른 수정(LC8f3 — 개정 15)

- **요청:** `textDocument/codeAction`(uri·range·context) → `CodeAction[]`. 서버는 클라이언트가 보낸 `context.diagnostics`가 아니라 **마지막 분석의 자기 진단** 중 그 문서에서 범위와 겹치는 것(빈 범위면 그 자리를 담는 것)마다 편집 생성기를 부른다 — 진단 문구를 해석하지 않고 코드·위치·컴파일 결과(구문 트리·심볼·타입)로 편집을 만든다. `context.only`가 있고 `quickfix`를 담지 않으면 `[]`(kind는 `.` 계층 — 빈 글자는 모든 kind를 담는다). 열린 `.spark` 문서가 아니면 `[]`.
- **항목:** `{ title, kind: "quickfix", diagnostics: [발행한 것과 같은 진단 객체], edit: { changes: { <uri>: [TextEdit] } }, isPreferred }`. 진단 하나에 수정이 하나면 `isPreferred: true`. title은 영어(실행 중 문구 규칙). 순서는 진단 순서(10.5절 정렬) → 표의 수정 순서.
- **편집 규칙:** 위치는 진단을 낸 컴파일의 원문 기준(열린 문서 = 마지막 분석 내용). 삽입은 빈 범위 TextEdit. 줄 하나를 차지한 선언(앞뒤가 공백뿐)을 지우면 그 줄 전체(줄 끝 LF·CRLF 포함)를, 아니면 그 범위와 뒤 공백을 지운다. 새 줄을 넣을 때는 그 줄의 들여쓰기를 따르고 줄 끝은 문서의 첫 줄 끝(CRLF·LF)을 따른다.

| 코드 | 수정 | 편집 |
|---|---|---|
| Q1 S0428·S0413 `?` 없는 객체 필드 | `Add '?' to the type` | 진단의 Type 노드 끝에 `?`(타입 표기가 없는 필드는 수정 없음) |
| Q2 S0412 null일 수 있는 값 | `Add '?? return'` · `Use '?.'` | 진단 노드가 지역 이름이고 그 지역 선언(`let x = 식;` — `var`·타입 표기·`?? return`이 없음)의 추론 타입이 `T?`이며, 감싼 함수·handler가 값을 돌려주지 않고, 선언과 진단 사이에 대기가 없고(await 뒤 `T?`는 `?? return`이 풀지 못한다), 그 지역의 다른 쓰임이 null을 다루지 않으면(`?.`·`??`·`if let`·null 비교 — 바꾼 뒤 그 쓰임이 오류다) 초기값 뒤에 ` ?? return`. 진단 노드가 `x.멤버`·`x.멤버(...)`의 받는 쪽이고 그것이 문장(`식;`·`_ = 식;`)이면 `.`을 `?.`로(대입 대상·값 자리는 `T?` 결과가 다른 오류) |
| Q3 S0317·S0318 모르는 이름·타입 | `Add 'import <경로>;'` | 이름 하나(식의 이름, 한 구간 타입 이름 — `L.Y`의 `Y`는 아님)일 때, import할 수 있는 모듈(같은 패키지·의존 패키지, 아직 import하지 않음, 최상위 이름이 이 모듈·별칭 없이 import한 모듈과 겹치지 않음 — SL 3.4절) 중 그 이름의 최상위 선언(S0318은 타입만)을 가진 모듈마다 하나 — 경로는 import 경로(의존 패키지는 `<패키지>.<경로>`), 패키지 이름 → 모듈 경로 순. 마지막 import 문 뒤 줄(같은 줄에 선언·블록 주석이 이어지면 그 import 바로 뒤에서 줄을 바꿔), 없으면 원문 처음(뒤에 빈 줄) |
| Q4 S0815 import하지 않은 확장 이벤트 | `Add 'import <경로>;'` | 그 경로의 대상(`World` 원천이면 World, 그 밖은 Actor)에 그 이름의 확장 이벤트를 선언한, import할 수 있는(Q3과 같은 판정) 모듈마다(Q3과 같은 삽입) |
| Q5 S0816 재진입 정책 없음 | `Add '@skipWhileBusy'` · `Add '@restart'` | handler의 `on` 토큰 앞에 attribute와 줄 끝·그 줄의 들여쓰기(`on`이 줄 처음이면 attribute 한 줄이 된다) |
| Q6 S0817·S0622 자리가 틀린·겹친 attribute | `Remove the attribute` | 그 attribute를 지운다(편집 규칙) |
| Q7 S0714·S0303·S0304·S0305 쓰지 않는·겹친·자기·Rocks import | `Remove the import` | 그 import 문을 지운다(별칭이 있는 겹친 import는 그 별칭이 쓰일 수 있어 수정 없음) |
| Q8 S0713 버린 결과 | `Discard the result with '_ ='` | 식 앞에 `_ = ` |
| Q9 S0601 `async` 밖의 `await`·최상위 `async fn` | `Declare the function 'async'` · `Remove 'async'` | class·struct 함수(`override`·`open`·`@rpc`·interface 구현은 `async`가 시그니처를 바꿔 다른 오류라 뺀다)와 최상위 `@test` 함수면 `fn` 앞에 `async `(`open`·`override` 뒤 — SL 3.6절). 대기가 없는 최상위 함수의 `async`는 그 토큰과 뒤 공백을 지운다(대기가 있으면 수정 없음) |
| Q10 S0803·S0620 모르는 hook·attribute | `Change to '<이름>'` | 컴파일러가 수정 예에 쓰는 같은 제안(`SimilarHook`·`SimilarAttribute` — 편집 거리 2 이하, 같으면 표 순서)이 있으면 이름 토큰을 바꾼다. hook은 인자가 없는 handler만(인자 모양이 hook마다 다르다 — 인자 없음은 모든 hook에 맞다), 그 hook이 이미 있는 class(S0806)와 자기 class 체인의 Sparks 이벤트를 hook으로 쓴 경우(컴파일러도 제안하지 않는다)는 수정이 없다 |
| Q11 태그 redirect의 옛 이름(진단 없음 — 개정 20) | `Change to '<새 이름>'` | 요청 범위와 겹치는 `Tag` 인자 중 컴파일이 redirect로 받은 것의 문자열 내용을 새 이름으로(ScriptRuntime 24장 28.8절 h3-D3 — `diagnostics` 없음, 진단 기반 수정 뒤) |

- **제안 이름 공용:** hook·attribute 이름 제안을 컴파일러 공개 목록(`LanguageCatalog.h`)의 `SimilarHook`·`SimilarAttribute`로 내보내고 검사기(S0803·S0620의 수정 예)도 그것을 부른다(사본 없음 — T13).
- **미룬 것(이유):** handler 골격(`@save`·`@net` 필드의 Changed 골격)은 진단이 없는 소스 동작(`source` kind)이라 진단 기반 빠른 수정과 따로 — VS Code 확장(LC8g) 뒤 필요할 때. `Soft` → `try await X.Load()`는 S0401의 기대 타입을 도구가 알아야 한다(진단에 구조화된 수정을 싣는 컴파일러 변경이 먼저 — 후속). `@formerly`는 옛 이름을 알아야 한다(ID manifest의 은퇴 이름 — `sparks ids`와 함께 후속). 이름 충돌 시 이름 변경은 rename(L3)과 함께.

### 11.8 시험(LC8f)

- LC8f1: hover golden(표의 종류마다 — 문서 주석·추론 타입·엔진 schema 위치), 정의 이동(사용자·엔진 field·함수·enum case·import·언어 이름 null), 서식(바뀜·같음·구문 오류·열지 않은 문서·manifest), 위치 역변환(서로게이트 가운데·줄 끝 넘음·마지막 줄 넘음·BOM·CRLF), 할당 실패 전수.
- LC8f2: 자리마다 후보 golden(이름·종류·순서), core 숨김, Unity 별칭, prefix fuzz(corpus 원문의 모든 토큰 경계에서 요청 — 실패·빈 응답 오류 없이 결정적, 같은 요청 두 번 같은 결과), 할당 실패 전수.
- LC8f3: 코드마다 편집 golden(title·편집 범위·새 글자), 편집 적용 뒤 원문을 다시 분석하면 그 자리의 그 코드 진단이 없다, CRLF 문서의 줄 삽입·삭제, 범위 밖 진단은 대상 아님, `context.only`, 열지 않은 문서, 할당 실패 전수.

### 11.9 구현(LC8f1)

- **파일:** `Private/LspQueries.cpp`(커서의 이름 `LspNameAt`·선언 모양 `LspAppendDeclaration`·hover `LspAppendHover`·정의 `LspDefinition`·읽기 전용 판정 `LspIsReadOnly`), `LspServer.h`의 `LspVisitNames`(노드 → 이름·심볼 — 의미 강조와 공용, 11.2절), `LspText`의 `LspOffsetOf`, `LspServer.cpp`의 `Hover`·`Definition`·`Formatting`과 공용 `ModuleOfUri`·`UriOfSource`·`PositionParams`(위치 인자는 0 이상 uint32 범위 정수 — 아니면 -32602).
- **설계와 달라진 곳:** 선언 위치 줄은 사용자 모듈이 ``Declared at `<패키지>/<모듈 경로>:<줄>`.``, schema가 ``Declared in the engine schema at `<파일 이름>:<줄>`.``(기기마다 다른 절대 경로를 보이지 않는다). 언어 함수의 매개변수는 이름 없이 타입만(`async fn Delay(float, Clock)`), prelude enum case는 `Clock.Game`, prelude 값은 이름만(`Log`).
- **함께 고친 것:** 엔진 필드의 읽기 전용(schema `access` 기본 `read`)을 hover(`let`)와 의미 강조(`readonly`)가 보지 않았다 — `LspIsReadOnly`로 둘 다(의미 강조 golden의 `Owner`가 `property readonly defaultLibrary`로).
- **시험(`SparksToolsLspQueryTests`):** `SparksLsp_HoverAndDefinitionGolden`(30자리 — import·class 선언·엔진 기반·필드·`let` 필드·이벤트·이벤트 매개변수·async 메서드·매개변수·지역 선언/사용(추론 타입)·prelude 함수·타입·case·엔진 필드·prelude 값·언어 함수·import한 함수·enum·case·const·최상위 fn·타입 사용·멤버·이름 끝 자리·키워드·문자열 — 정의 자리와 hover 전문 golden, 문서 주석 두 줄), `SparksLsp_Formatting`(바뀜·같음·구문 오류·CRLF → LF·열지 않음·manifest), `SparksLsp_PositionsToOffsets`(BOM·CRLF·이모지 뒤·서로게이트 가운데·줄 끝 넘음·마지막 줄 넘음·이름 끝, 위치 인자 틀림 4가지 -32602), `SparksLsp_QueryAllocationFailure`(hover·정의 5자리·서식 — 3이거나 같은 출력). lifecycle golden의 "지원하지 않는 요청"은 `textDocument/references`(L3)로.
- **리뷰 반영:** 사용자 함수·이벤트의 매개변수를 심볼에서 모아 버린 매개변수(`_` — 심볼 없음)가 빠짐 → 선언의 매개변수 목록에서(`event Door.Opened(by: Actor, _: int)`). 반환 타입의 void 판정이 임시 글자를 만들어 그 할당 실패를 삼킴 → 타입 표의 내장 심볼로. 지역 타입의 초기값 추론 대체 → 뺌(검사기가 추론 타입을 심볼에 둔다 — 오류 자리에서 틀린 타입을 보이지 않게). import 경로 앞부분 이름도 대상 모듈로(11.4절). `LspOffsetOf`가 외톨이 CR에서 멈춰 `LspPositionOf`와 왕복이 어긋남 → CRLF의 CR에서만. BOM 문서의 서식이 늘 편집을 냄 → BOM 뒤 내용과 비교. 선언 위치 줄의 schema 판정을 "모듈이 아님"에서 "schema 원문"으로. 엔진 기반에도 `Rocks.` 접두. prelude 함수의 async 판정을 함수 갈래와 같게. 시험: hover golden 47자리(struct·interface·interface 메서드·interface 기반·별칭 선언/사용·import 경로 앞 이름·선택 타입·`Array<T>`·`int`·엔진 함수·엔진 enum·엔진 case·문맥 이름·버린 매개변수 더함), 위치 역변환에 줄 끝 clamp가 이름으로 드러나는 자리·외톨이 CR, 서식 BOM, 정수 아닌 위치(-32602).
- **한계:** `this`·attribute 이름·`on` 경로의 hook 이름(`on Tick`)은 심볼이 없어 hover·정의가 없다(LC8f2에서도 hook hover는 넣지 않았다 — 자동완성 detail이 hook의 매개변수 모양을 보인다, 요구 시 13절). 엔진 schema에 문서가 없다(EI). hover 위치 줄은 열린 문서의 저장 전 내용 기준이다. 외톨이 CR을 줄 끝으로 보는 LSP 클라이언트와는 그 줄 뒤 위치가 어긋난다(10.6절 — 원문 줄은 LF 기준). 엔진 이벤트(`Owner.Damaged`)는 `on` 경로 뒤 이름에 심볼이 없어 hover가 없다. 서로게이트 가운데 위치의 보정(글자 시작)은 문자열 안이라 이름 질의로는 드러나지 않는다.

### 11.10 구현(LC8f2)

- **파일:** 컴파일러 `Public/SparksCompiler/LanguageCatalog.h`·`Private/LanguageCatalog.cpp`(hook·Unity 이름·언어 이름 판정), `Private/TypeFacts.h`(표만 읽는 타입 판정 — `Compilation::MemberAvailable`과 타입 검사가 함께 쓴다), 도구 `Private/LspCompletion.cpp`(후보 모으기·주석/문자열 판정·detail), `LspServer.cpp`의 `Completion`과 분석 공용 `Build`(작업 공간 읽기·문서 겹치기·단계·경로 key — `Analyze`와 snapshot이 함께 쓴다)·`ModuleOfKey`.
- **한 목록(사본 없음):** hook 목록은 `LanguageHooks()`가 정본이다 — `CheckEvents`의 hook 검사, `LanguageNames`의 멤버 이름 진단(옛 사본 `HookNames`·`UnityHooks`를 지움), `CheckDeclarations`의 core `on Validate` 판정이 이 목록을 읽는다. attribute는 규칙 표(`CheckContexts`)에 full 칸을 더해 `LanguageAttributeAt`으로 내보내고 core 검사(S1113)도 그 칸을 본다(옛 사본 `FullOnlyAttributes`를 지움). 키워드는 lexer 표에 full 칸(`interface`·`open`). `Class<T>`의 이름은 `FullOnlyPreludeTypeName`.
- **원소 조건:** 언어 멤버의 [==]·[<]·[값]·[객체] 판정(`MemberAvailable`)과 그 아래 판정(`IsEquatable`·`IsOrdered`·`IsObjectType` 등)을 `TypeFacts`로 옮겼다. 타입 검사는 같은 함수를 부른다(동작 불변) — `Array<Point>`(struct)에는 `Contains`·`IndexOf`·`Remove`·`Sort`가 후보가 아니다.
- **snapshot:** 열린 문서 내용의 커서 자리(접두 뒤)에 구멍을 넣고 Types 단계까지 컴파일한다(문맥·수명 규칙은 후보에 쓰지 않는다). 구멍 토큰은 접두 시작 자리에서 시작하는 식별자 토큰이다. 접두가 숫자로 시작하면 빈 목록이다.
- **자리 판정:** 앞 토큰 열 `이름 . 이름 . |`의 앞 토큰이 `@`(이름 없음)·`on`·`emit`·`import`면 그 자리, 아니면 구멍 노드로: `Member`는 멤버, `Identifier`·노드 없음은 이름 범위, 경로의 `Name`은 그 경로를 가진 노드가 `Type`·`as?`면 타입 자리·class 기반 목록이면 기반 목록, 그 밖의 `Name`(선언 자리의 새 이름)은 빈 목록.
- **설계와 달라진 곳:** `on`·`emit` 후보를 SL 3.12절 원천 표대로 좁혔다(11.6절 — 첫 설계의 "자기·기반의 이벤트"는 S0803 자리였다). 기반 목록은 SL 3.9절대로 자리마다 다르다(첫 자리 확장 가능한 object·asset·`open class`, 뒤 자리 interface). `Changed`는 Sparks `var` 필드와 schema `changed`가 있는 엔진 필드만. 확장 이벤트(`event Actor.X`)는 이 모듈이나 직접 import한 모듈의 것만(S0815 — 멤버 접근·`on`·`emit` 모두). 최상위 prelude 함수(`Delay`·`All`)는 함수(kind 3)로. 지역의 범위: 지역 선언은 그 블록에서 선언 뒤(자기 초기값 안은 아님), `if (let x = …)`는 then 블록, `for (x in …)`는 본문, 매개변수는 선언 전체 — 노드 범위의 끝 자리는 밖이다(`{ }|`).
- **주석·문자열:** 커서가 `//` 주석(줄 끝 포함)·닫힌 `/* */` 안·닫히지 않은 블록 주석 뒤·문서 주석·문자열 조각(보간 밖 — 토큰의 문자열·보간 중첩으로 판정, 닫히지 않은 문자열의 줄 끝 포함)·verbatim 문자열 안이면 빈 목록이다. 보간 `${…}` 안은 이름 범위다.
- **시험(`SparksToolsLspCompletionTests`):** `SparksLsp_CompletionGolden`(72자리 — 멤버: class 값·접두·이름 가운데·`?.`·string·`Array<struct>`·`Array<int>`·enum·prelude enum·이름 공간·별칭·문맥 이름·엔진 enum·엔진 object(보이는 확장 이벤트만)·Unity `GetComponent`·재정의 한 번; 이름 범위: 접두·엔진 타입·키워드·숫자·`_`·문장 처음 전체·지역 선언 뒤·자기 초기값·`for` 안/뒤·`if let`; 빈 자리: 줄·블록 주석·문서 주석·문자열·닫히지 않은 문자열·verbatim·보간 안 문자열(블록 주석 뒤·보간 안은 후보); 타입: 접두·별칭 뒤·타입 인자·선언 이름; `on`: 전체·Unity 접두·객체 필드·필드의 필드·구간 넷·string·`let`·엔진 객체 필드·`changed` 있는/없는 엔진 필드·객체 배열·`World`·Actor 아닌 `this`·Actor class의 `on`·`this`; `emit`: 자기 이벤트만·Actor class·`this`·지역; attribute; 기반 목록 첫/뒤 자리·자기 자신 제외; import·segment·의존 패키지; core 기반 목록 첫/뒤·attribute·`on`·키워드 `o`·`Cl`), `SparksLsp_CompletionEdges`(열지 않은 문서·manifest·작업 공간 밖 문서는 빈 목록, 위치 없음 -32602), `SparksLsp_CompletionBomAndCrlf`(BOM·CRLF 문서가 LF와 같은 후보), `SparksLsp_CompletionLimit`(1,100개 → 앞 1,000개와 isIncomplete), `SparksLsp_CompletionFuzz`(사례 원문의 모든 토큰 경계 — 응답 형식, 두 번 돌린 출력이 같다), `SparksLsp_CompletionAllocationFailure`(멤버·`on` 자리 — 3이거나 같은 출력). lifecycle golden의 capabilities에 `completionProvider`.
- **리뷰 반영:** `on |`이 자기 이벤트(S0803)를, `on this.|`가 Actor 아닌 class에서 필드·Sparks 이벤트를, `on F.|`가 `Changed` 없는 필드·언어 멤버·배열 멤버를, `on F.G.|`가 이벤트를 냄 → SL 3.12절 원천 표대로. `let` 필드에 `Changed` → `var`만. `emit |`가 기반 체인(S0811)·확장 이벤트를 냄 → 자기 이벤트만, `emit this.|`·`emit t.|` 더함. 확장 이벤트가 import와 무관하게 보임 → S0815 규칙대로. 기반 목록이 확장 불가 타입·`open` 아닌 class·자기 자신·첫 자리 interface를 냄 → SL 3.9절대로. 범위 판정이 노드 끝 자리를 안으로 봄(`{ }a|`에 `a`) → 끝은 밖. 중복 제거가 같은 순위 안에서만 → 순위와 무관하게. `MemberAvailable` 주석에 receiver 범위 조건.
- **한계:** 이름 범위 근사라 같은 블록의 뒤쪽 선언·다른 분기의 지역은 걸러지지만 중첩 함수가 없어 그 밖의 가림은 보지 않는다. 엔진 이름의 `Rocks.` 한정 경로, RPC 접두(`Server.`), 확장 이벤트 선언 자리, 제네릭 타입 매개변수는 후보가 아니다. 요청마다 작업 공간을 다시 읽어 컴파일한다(문서 크기에 비례 — 증분 분석은 후속). prefix fuzz는 사례 원문의 토큰 경계이며 corpus 전체가 아니다.

### 11.11 구현(LC8f3)

- **파일:** 도구 `Private/LspCodeActions.cpp`(편집 생성기 — 표 Q1–Q10), `LspServer.h`의 `LspFix`(제목·원문 byte 범위·새 글자 — 수정 하나는 편집 하나)·`LspCollectFixes`, `LspServer.cpp`의 `CodeAction`과 공용 `AppendDiagnostic`(발행과 빠른 수정이 같은 진단 객체)·`PositionOf`. 컴파일러 `LanguageCatalog.h`의 `SimilarHook`·`SimilarAttribute` — S0803·S0620의 수정 예가 이것을 부른다(옛 거리 계산 사본 두 곳을 지움).
- **겹침:** 빈 범위면 그 자리를 담거나 경계에 닿는 진단, 아닌 범위는 반열린 구간 [시작, 끝)과 겹치는 진단이 대상이다(LSP 범위는 반열림). 시작이 끝보다 뒤면 바꿔 본다.
- **편집의 세부:** import 줄은 마지막 import 문 끝 뒤 첫 줄 끝 다음 자리(원문이 그 줄에서 끝나면 앞에 줄 끝), import가 없으면 원문 처음(BOM 뒤)에 `import X;` + 빈 줄. 이미 import한 모듈(별칭 import 포함)은 후보가 아니다. `?? return`은 지역 선언에 타입 표기가 없고(추론 타입이 `T?`) `?? return`이 아직 없을 때만.
- **시험(`SparksToolsLspCodeActionTests`):** `SparksLsp_CodeActionGolden`(50사례 — Q1–Q10 전부와 각 조건의 수정 없음 사례: 값을 돌려주는 함수·`var`·타입 표기·중첩 블록·대입 대상·null을 다루는 다른 쓰임·await 뒤 읽기, BOM·CRLF·별칭 import 뒤·줄 주석 뒤·같은 줄 코드·블록 주석 앞 import, 여러 후보·이름 겹침·별칭 한정 타입, 다른 대상·의존하지 않는 패키지의 확장 이벤트, tab 들여쓰기·선언과 같은 줄의 attribute, 줄 끝 없는 마지막 줄, 별칭 있는 겹친 import, `override`·대기 있는 최상위 `async`·`@test`, 자기 이벤트·인자 있는·이미 있는 hook, 한글 뒤 UTF-16 열; 수정마다 title·범위·새 글자·`isPreferred`, 그리고 원문과 편집을 적용한 원문을 새 서버로 열어 대상 코드가 없어지고 다른 코드가 늘지 않음), `SparksLsp_CodeActionEdges`(범위 밖 진단 `[]`, `only: ["refactor"]`는 `[]`·`["quickfix"]`는 수정, 열지 않은 문서·manifest `[]`, range 없음 -32602), `SparksLsp_CodeActionAllocationFailure`(재진입 두 수정과 import 추가 — 3이거나 같은 출력). lifecycle golden의 capabilities에 `codeActionProvider`.
- **리뷰 반영:** `?.`가 대입 대상·값 자리에서 새 오류(S0731·타입) → 문장일 때만. `?? return`이 `var`·await 뒤 읽기·null을 다루는 다른 쓰임에서 새 오류 → 그 경우 뺌. `async` 넣기가 `override`·interface 구현·`@rpc`에서 시그니처 오류 → 뺌, 최상위 `@test`는 넣음, 대기 있는 최상위 함수의 `async` 지우기 → 뺌. hook 이름 바꾸기가 인자 있는 handler·이미 있는 hook에서 새 오류 → 뺌, 자기 이벤트 판정이 확장 이벤트까지 보던 것 → class 체인만(컴파일러와 같게). import 추가가 별칭 한정 타입·이름 겹침·의존하지 않는 패키지·다른 대상의 확장 이벤트에 나옴 → 판정 공용(`CanImport`), 같은 줄 코드·블록 주석이 이어질 때 자리. 별칭 있는 겹친 import 지우기 → 뺌. `context.only`의 kind 계층·빈 글자, 비지 않은 범위는 반열림. 시험은 적용 뒤 "다른 코드가 늘지 않음"까지 본다.
- **한계:** 수정은 진단을 낸 그 컴파일(마지막 분석)의 원문 기준이라 클라이언트가 그 뒤 고친 내용과 어긋나면 클라이언트가 버전 불일치로 버린다(문서 버전을 편집에 싣는 `documentChanges`는 후속). 표 밖 코드와 11.7절 "미룬 것"은 수정이 없다.
