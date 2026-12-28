# Sparks 도구 — LC8c 서식

[목차](README.ko.md)

## 8. LC8c 설계(개정 5)

### 8.1 API와 입력

- `SparksCompiler/Formatter.h` — `Result<bool> FormatSource(Allocator&, const SourceSet&, SourceId, DiagnosticList&, StringBuilderBase& out)`: 원문 하나의 공식 서식을 out에 붙인다. 값 false는 어휘·구문 진단(S01xx·S02xx — `ParseFile`이 내는 것)이 있어 서식하지 않음이다(진단은 diagnostics에, out은 그대로). 의미 진단(이름·타입 등)은 보지 않는다(서식은 파일 하나의 구문만 쓴다).
- **주석 수집:** lexer에 주석 범위 수집(`TokenizeWithComments` — 공개, 언어 서버도 쓴다)을 더한다. 일반 줄 주석(`//`, 문서 주석 `///`는 이미 토큰)과 닫힌 블록 주석의 범위를 원문 순서로 돌려준다. 컴파일 경로(`Tokenize`)는 그대로다(주석 배열을 만들지 않는다).
- **구문 정보:** 토큰은 `ParseFile`의 트리 토큰을 쓴다. 트리에서 가린다: 타입 인자의 `<`·`>`(`Type`·`Identifier`·`Member` 노드의 타입 인자 목록 — 여는 `<`는 이름 토큰 다음, 닫는 `>`는 깊이를 세어 찾는다. 타입 인자를 닫는 `>=`는 트리 토큰에서 `=`로 바뀌어 있으므로 그 앞 한 글자 `>`를 닫는 토큰으로 되살린다), 단항 `!`·`-`(`Unary` 노드), attribute의 끝 토큰(`Attribute` 노드 범위의 끝), enum 본문의 `{`(`Enum` 노드).
- **문자열:** 문자열 리터럴(`"`부터 닫는 `"`까지, 보간 포함)과 verbatim 문자열은 원문 그대로 하나의 단위다(보간 안은 서식하지 않는다 — 값 보존이 확실하다. 보간 서식은 요구 시).

### 8.2 알고리즘(token 열 위 한 번 걷기)

단위(토큰·문자열·주석)를 원문 순서로 걸으며 단위 사이에 줄바꿈 여부·빈 줄·공백만 정한다(token 글자는 그대로 — 줄 끝 CRLF는 LF, 주석의 줄 끝 공백은 지운다).

- **줄바꿈:** 앞이 줄 주석이면 반드시. 주석이 원문에서 앞 단위와 같은 줄이면 그 줄에 둔다(뒤 주석). `{`·`,`·`;`·(`}` 뒤의) `else` 앞은 줄을 바꾸지 않는다(앞 줄에 붙인다). `;`·`{`·`}` 뒤, `}` 앞, 문서 주석 앞뒤는 반드시. 그 밖은 원문에 줄바꿈이 있을 때만.
- **빈 줄:** 원문의 빈 줄은 하나로 줄이고, `{` 바로 뒤와 `}` 바로 앞은 없앤다. 최상위에서 선언(`;`·`}`로 끝난 것) 뒤에 다음 최상위 항목이 오면 빈 줄 하나를 넣는다(둘 다 `import`면 원문을 따른다 — 그 앞의 주석·문서 주석·attribute도 항목에 든다). 파일 처음의 빈 줄은 없애고 끝은 LF 하나.
- **들여쓰기:** 열린 `{` 수 × 4 + 단계 × 4. 단계는 그 줄 앞에서 열려 아직 닫히지 않은 `(`·`[`를 연 줄의 수(같은 줄에서 연 여러 괄호는 하나), 그리고 문장이 괄호 밖에서 줄을 바꿔 이어지면 1을 더한다(경계 — `;`·`{`·`}`·문서 주석·attribute 끝·enum 본문의 `,` — 뒤의 줄은 이어지는 줄이 아니다). 닫는 `}`·`)`·`]`로 시작하는 줄은 그 줄에서 닫는 것을 빼고 센다. 자기 줄의 주석은 그 자리 다음 줄과 같은 들여쓰기다(닫는 괄호 조정 없음).
- **공백(같은 줄):** 없음 — `,`·`;`·`)`·`]`·`.`·`?.`·`..<`·`:`·후위 `?`·타입 인자 `<`·`>` 앞, `(`·`[`·`.`·`?.`·`..<`·`@`·단항 연산자·타입 인자 `<` 뒤, 이름·`)`·`]`·`this`·문자열·타입 인자 `>` 뒤의 `(`(호출), 이름·`)`·`]`·`this`·문자열 뒤의 `[`(색인). 그 밖은 한 칸(키워드 뒤 `(`, 이항 연산자 앞뒤, `,`·`:`·`;` 뒤, `{` 앞, 주석 앞뒤).
- **멱등:** 출력은 위 규칙의 고정점이다(다시 서식하면 같다 — 줄바꿈은 원문에 있던 것과 강제한 것만, 빈 줄은 0·1, 공백은 규칙만으로 정해진다).

### 8.3 fmt 명령

- `sparks fmt [--check] <경로>...` — 작업 공간(T3)의 모듈 원문 중 인자 아래 모듈(폴더 인자는 그 폴더 아래 — 패키지 안 하위 폴더면 그 아래만, 파일 인자는 그 파일, 섞어도 합집합)을 서식한다. `dump`도 같은 대상 규칙이다. 컴파일하지 않는다(패키지 manifest·schema 진단은 보지 않는다).
- `fmt`: 서식이 다른 파일을 원자적으로 바꾼다(LC8b `ReplaceFile`). 출력 `formatted K of M files`. `--check`: 쓰지 않고 다른 파일마다 `<경로>: not formatted`, 출력 `K of M files need formatting`.
- 어휘·구문 진단이 있는 파일은 진단을 쓰고 건드리지 않는다(요약 `N errors in M files (not formatted)`). 종료: 0(모두 서식됨·바꿈), 1(진단 있음, `--check`에서 다른 파일 있음), 2(사용법), 3(입출력·할당). `--check`는 `fmt`에만.

### 8.4 시험(LC8c)

- 서식 golden: `SparksCompiler/Tests/Formatting/<이름>.spark`(입력) → `<이름>.fmt`(기대 출력) — 규칙마다 사례(공백·연산자·타입 인자·`>=` 분리·단항·괄호 줄바꿈·이어지는 줄·블록·`} else`·빈 줄·최상위 빈 줄·주석 자리·문서 주석·attribute·enum·switch·문자열·verbatim·CRLF·탭).
- corpus 전체: conformance의 모든 `.spark`(폴더 사례·revision 포함) 중 어휘·구문 진단 없는 것마다 멱등(fmt(fmt(x)) = fmt(x)), token 열 보존(토큰 글자 열이 같다 — `>=` 분리는 `>`·`=`로 맞춰 비교), 주석 글자 열 보존, 서식 결과도 진단 없음.
- 구문 오류 파일은 false·out 그대로. 할당 실패 전수(FormatSource, fmt 명령).
- `fmt` 명령 시험: 바꿈·같으면 쓰지 않음·`--check`(1)·구문 오류 파일(1, 그대로)·파일 인자.

### 8.5 구현과 리뷰 반영(개정 6)

- **파일:** `SparksCompiler` — `Public/Formatter.h`·`Private/Formatter.cpp`, `Lexer.h`의 `TokenizeWithComments`(공개 — 언어 서버도 쓴다). `SparksTools` — `Private/FmtCommand.cpp`, `Command.cpp`(`--check` — `fmt`에만, 한 번만), 작업 공간의 인자 선택(`WorkspaceFile::selected` — 폴더 인자 아래·파일 인자).
- **주석 자리 규칙(리뷰 반영):** 줄 처음 블록 주석 뒤라도 `}`는 자기 줄로 간다. `}`와 `else` 사이에 블록 주석이 있어도 `} /* c */ else {` 한 줄이다(줄 주석이 있으면 줄을 바꾼다 — 바꿀 수 없다). `{` 뒤 첫 줄바꿈까지(같은 줄 뒤 주석이 있어도)와 문서 주석 뒤에는 빈 줄을 두지 않는다. 자기 줄에 오는 `{`(앞이 줄 주석)는 이어지는 줄 들여쓰기를 받지 않는다. 문서 주석도 줄 끝 공백을 지운다.
- **한계:** `;`·`,` 앞의 줄 주석(`y() // c` 다음 줄 `;`)은 줄을 바꿀 수밖에 없어 `;`가 이어지는 줄로 들여쓰인다(멱등). 줄 처음 블록 주석 뒤의 `)`·`]`는 그 줄에 남는다. 보간 `${ }` 안은 서식하지 않는다. `fmt` 쓰기 실패는 그 자리에서 3으로 끝난다(앞에서 바꾼 파일은 남는다 — build와 같다).
- **시험:** `SparksFormatter_Golden`(`Formatting/` 5사례 — Spacing·Blocks·Continuation·Comments·Edges), `SparksFormatter_CrlfTabsAndBlankEdges`(CRLF·탭·빈 파일·주석만·BOM), `SparksFormatter_SyntaxErrorsAreNotFormatted`, `SparksFormatter_CorpusIdempotentAndTokenPreserving`(conformance 전체), `SparksFormatter_CorpusVariantsIdempotentAndTokenPreserving`(corpus 원문마다 토큰 경계에 블록 주석·줄 주석을 끼우거나 모든 경계를 줄바꿈으로 바꾼 결정적 변형 셋 — 멱등·token 열·주석 열), `SparksFormatter_AllocationFailureEverywhere`(실패를 견딘 시도의 출력이 기준과 같음), `SparksTools_FmtRewritesAndChecks`·`SparksTools_FmtSelectsArgumentModules`·`SparksTools_FmtAllocationFailure`. 수동 확인(2026-11-23 Windows): `SparksCli fmt --check`(1)·`fmt`(0)·재검사(0).
