# MetaCompiler 속도 개선 계획

기준일: 2026-12-01, 개정 3(MCS0 측정 결과, 방향 변경 — clang AST JSON 경로를 UHT식 자체 헤더 파서로 바꾼다). 상태: MCS0 구현, MCS1·경로 정규화 기억 구현 중. 결정 MCD1–MCD9.

**방향 변경(개정 3, 사용자 결정 2026-12-01).** 리플렉션 메타 생성은 UE 방식으로 간다: clang `-ast-dump=json`(번역 단위 전체 덤프 — EngineModular 모듈 합 81억 자, 그중 모듈 자기 노드는 2.8%, 1.4절)을 버리고 모듈 헤더만 읽는 자체 파서(UHT식)로 바꾸며, 의미 검사는 생성 코드의 `static_assert`·템플릿으로 본 C++ 컴파일이 한다. 설계는 별도 문서(UHT식 헤더 파서 전환)로 쓴다. 그래서 clang JSON 경로를 다듬는 **MCS2(게임 조합 생략)·MCS3(AST 해석 축소)는 하지 않는다**(5·6절은 기록으로 남긴다). 파서와 무관한 MCS1(clang-format 묶음)과, 전환 전까지 모든 세션의 빌드를 바로 줄이는 경로 정규화 기억(1.4절)은 한다. MCS4(모듈 병렬)는 새 파서 뒤에 다시 정한다.

메타 단계 증분(`ROCKS_META_INCREMENTAL=on`, [빌드 결과 재사용](BuildReuse/README.ko.md) 2.7절)은 입력이 바뀌지 않은 모듈을 건너뛴다. 이 계획은 그래도 **돌아야 하는 모듈**(리플렉션 헤더나 그 의존 헤더가 바뀐 모듈, 새 작업 사본의 첫 빌드, origin 병합 직후)의 MetaCompiler 실행 자체를 줄인다. 사용자 보고: "메타컴파일 자체가 너무 오래 걸린다"(2026-12-01).

[빌드 결과 재사용](BuildReuse/README.ko.md)의 MI3(모듈 병렬, 2.9절)과 MI4(MetaCompiler 고정 비용, 2.10절)를 이 문서가 구체화한다. 그 두 절은 이 문서를 가리킨다. 이름은 Rocks 이름이다. 대상 코드는 `Programs/Rocks.MetaCompiler`(CompilerDriver·ClangAstParser·ClangInvocation)와 `Programs/Rocks.Build.Cli`(MetadataRunner·MetadataSession)다.

UE 대응: UHT는 clang을 쓰지 않고 자체 C++ 헤더 파서로 모듈 헤더만 읽는다(`Engine/Source/Programs/Shared/EpicGames.UHT/Parsers/`, UE 5.8). 그래서 UHT에는 이 문서의 비용 항목(전체 번역 단위 JSON AST, 게임 조합 재파싱)이 없다. Rocks는 clang 의미 분석(정규 형식, base 해석, 닫힘)을 계속 쓰고(ReflectionFoundations), 그 위에서 비용을 줄인다.

## 1. 측정

### 1.1 메타 단계 단계별 시간(2026-12-01, wt-ut5 EngineModular Debug, shadow 모드 첫 빌드)

`<out>/Metadata/meta-report.json`(MI0 계측)의 값이다. 메타 단계 1,190.9초 중 리플렉션 모듈 37개의 실행 합이 1,149.5초다. 모듈은 차례로 돈다(병렬 없음). 셰이더 파라미터는 6.0초다.

| MetaCompiler 단계 | 합(초) | 비율 | 내용 |
|---|---|---|---|
| `game-ast` | 416.6 | 36% | 게임 조합(`ROCKS_WITH_EDITOR=0`, `ROCKS_WITH_EDITOR_DATA=0`) clang 재실행, 그 JSON AST 해석, 두 변형 비교(`CompilerDriver.cs:149–159`) |
| `parse` | 380.8 | 33% | 본 clang JSON AST의 C# 해석(`ClangAstParser.Parse` — 전체 DOM 위 6번 순회), EditorOnly 배치 검사 |
| `format` | 158.8 | 14% | 생성 파일마다 `clang-format` 프로세스 하나(`CompilerDriver.cs:278–301`), 실행마다 `--version` 확인 |
| `ast` | 68.3 | 6% | 본 clang `-ast-dump=json` 실행 |
| `validate` | 50.6 | 4% | 생성 헤더마다 검증 컴파일(`--jobs` 병렬) |
| `probes` | 44.3 | 4% | 정규 형식·닫힘·Binds·Within·native 멤버 탐침 |
| `write` | 12.9 | 1% | 생성물 쓰기 |

| 모듈 | 벽시계(초) | parse | game-ast | format | validate | MetaCompiler 최대 working set |
|---|---|---|---|---|---|---|
| MaterialSchema | 234.3 | 93.5 | 92.7 | 25.7 | 15.1 | 1.42 GB |
| UiWidget | 128.5 | 39.5 | 39.4 | 32.5 | 6.8 | 4.28 GB |
| ReflectionTestFixtures | 87.5 | 29.6 | 28.3 | 16.5 | 2.9 | 3.66 GB |
| World | 73.1 | 20.2 | 21.3 | 21.1 | 4.6 | 2.86 GB |
| Mesh | 59.0 | 22.9 | 23.9 | 5.9 | 1.7 | 2.74 GB |
| WorldIntegration | 58.1 | 20.1 | 24.6 | 3.9 | 1.2 | 3.62 GB |
| AssetTestFixtures | 54.3 | 15.3 | 20.0 | 12.4 | 0.9 | 3.39 GB |
| Material | 39.9 | 15.5 | 16.9 | 3.0 | 1.1 | 2.31 GB |

- **clang 자체는 싸다.** MaterialSchema의 본 clang 실행(`ast`)은 1.4초인데 그 JSON 해석(`parse`)은 93.5초다. 비용의 대부분이 MetaCompiler 안의 C# JSON 처리다(2026-11-28 MI0 측정에서도 같다 — BuildReuse 2.12절).
- `game-ast`는 clang 한 번(`ast`와 비슷, 1–4초)과 같은 크기의 JSON 해석 한 번이다. 그래서 `game-ast` ≈ `parse`다.
- 최대 working set은 0.5–4.3 GB다. JSON 문자열(UTF-16)과 DOM을 통째로 메모리에 둔다(`ClangInvocation` stdout `string` → `JsonDocument.Parse`).

### 1.2 clang-format 묶음 탐침(MaterialSchema 생성 파일 410개, 4.7 MB)

고정 판 clang-format 21.1.6, MetaCompiler의 `.clang-format`, 같은 파일이다.

| 방식 | 벽시계(초) |
|---|---|
| 파일마다 프로세스(지금) | 20.5 |
| 프로세스 하나에 전부(`-i`) | 10.4 |
| 52개씩 8 프로세스 병렬(`-i`) | **2.9** |

- 빈 입력 프로세스 하나의 기동 비용은 약 41 ms다. EngineModular 생성 파일 1,202개면 기동만 약 49초다. 나머지는 서식 작업 자체이고 병렬로 나눌 수 있다.

### 1.3 게임 조합 생략 가능 범위(같은 빌드의 의존 기록으로 계산)

메타 기록(`meta-cache.json`)의 모듈별 의존 파일(툴체인 소유 파일 제외 — 표준 헤더에는 Rocks 매크로가 없다)에서 `ROCKS_WITH_EDITOR`(접두로 `ROCKS_WITH_EDITOR_DATA` 포함) 식별자를 찾았다.

| 검사 방식 | 생략 가능 모듈 | 생략 가능 `game-ast` |
|---|---|---|
| 파일에 문자열이 있는가 | 0 / 37 | 0초 — 모든 모듈이 `Compiler.h`·`Annotations.h`·`TypeSchema.h`·`EditChange.h`를 연다 |
| 주석을 빼고, `Compiler.h`의 값 검사 블록(두 변형 모두 조건이 거짓인 `#if … #error`)을 뺀다 | **23 / 37** | **242.4초 / 416.6초**(MaterialSchema 92.7초, UiWidget 39.4초, World 21.3초 포함) |

- `TypeSchema.h`·`EditChange.h`·`Annotations.h`는 주석에서만 그 이름을 쓴다. `Compiler.h`는 두 값이 정의됐는지와 0·1인지 `#error`로만 검사한다. 두 변형(1·1과 0·0) 모두 그 조건이 거짓이라 같은 갈래(아무것도 없음)가 선택된다.
- 그래도 돌아야 하는 14개 모듈은 실제로 `#if ROCKS_WITH_EDITOR_DATA` 블록이 있는 헤더(Material·Texture·Mesh·PerPlatform*·PackageWriter·생성 헤더 등)를 연다.

### 1.4 MCS0 세부 계측(2026-12-01, 같은 작업 사본, shadow 첫 빌드 — 메타 단계 883.1초, 모듈 합 851.7초)

모듈 37개의 phase report(형식 판 2) 합이다. 구간은 겹친다 — 경로 정규화(`canonicalPath`)는 `visit`·`validateAnnotationPlacement` 안에서 불린다.

| 구간 | 합(초) | 내용 |
|---|---|---|
| `canonicalPath` | **291.2** | `CanonicalPath.Resolve` 306,955번 — 경로 구성 요소마다 파일 시스템 조회(존재·link 확인). `OwningInput`이 선언마다 모듈 입력 수만큼 부른다(`ClangAstParser.cs:441`). MaterialSchema 116,229번·114.8초 |
| `format.processes` | 140.4 | clang-format 프로세스 1,198개 |
| `parse.visit` + `game-parse.visit` | 98.5 + 111.0 | 선언 순회(위 경로 정규화 포함) |
| `parse.validateAnnotationPlacement` + 게임 | 97.3 + 91.4 | annotation 위치 검사(경로 정규화 포함) |
| `game.clang` | 54.9 | 게임 조합 clang 실행 |
| `parse.json` + 게임 | 26.7 + 19.9 | `JsonDocument.Parse` |
| `parse.indexLocations` + 게임 | 15.8 + 11.1 | 위치 색인 |
| 나머지 색인·검사 | 약 25 | |

- JSON 크기: 본·게임 각각 모듈 합 **81.8억 자**(UTF-16 약 16 GB), 위치가 있는 노드 112.9만 개 중 **모듈 자기 노드 3.1만 개(2.8%)**. MaterialSchema 한 모듈이 1.52억 자다.
- 모듈 DAG 임계 경로 303.4초: CoreTypeBindings → NodeGraph → MaterialSchema → Material → Mesh → WorldIntegration.
- 결론: 가장 큰 단일 원인은 JSON 크기가 아니라 **같은 경로를 실행마다 수십만 번 파일 시스템으로 다시 푸는 것**이었다(기억하면 거의 0). 그다음이 clang-format 프로세스와 거대 JSON 순회다. 경로 정규화는 실행마다 결과를 기억하도록 바로 고친다(MCD9). 거대 JSON 자체는 방향 변경(UHT식 파서)이 없앤다.

## 2. 원칙

1. **생성물 byte 동일.** 모든 단계 전후로 EngineModular·Sandbox의 모든 생성 파일(헤더·소스·descriptor·binding schema·inventory)이 byte 단위로 같아야 한다. 진단(RMC 코드·위치·문구)도 같아야 한다. 같지 않으면 그 단계는 끝나지 않은 것이다.
2. **단계마다 전후 측정.** 1.1절과 같은 조건(EngineModular 첫 빌드, `ROCKS_META_INCREMENTAL=shadow` — 모든 모듈이 돈다)의 `meta-report.json`으로 잰다. 숫자는 이 문서 7장에 적는다.
3. **조용한 대체 금지.** 생략(MCS2)·묶음(MCS1)이 쓸 수 없는 경우는 그 원인을 phase report에 적는다. 계약 위반(예: clang-format이 파일 하나를 처리하지 못함)은 그 파일 이름과 함께 오류다.
4. 이전 방식은 남기지 않는다(하위 호환 없음). 시험용으로 생략을 끄는 MetaCompiler 옵션 하나만 둔다(MCD4).

## 3. MCS0 — 계측 보강(먼저)

1.1절은 단계 경계만 잰다. `parse` 93.5초가 JSON 크기 때문인지, 특정 순회의 알고리즘 때문인지 모른다. MCS3의 방식을 정하기 전에 잰다(근본 원인을 재서 정한다).

- phase report(`--phase-report`, 형식 판 2)에 더한다:
  - 본·게임 clang stdout byte 수, JSON 노드 수, 그중 모듈 입력 파일에 위치한 노드 수.
  - `ClangAstParser.Parse` 안 구간: `JsonDocument.Parse`, `IndexLocations`, `IndexRecords`, `IndexClosure`, `BindPrefixMarkers`, `ValidateAnnotationPlacement`, `Visit`, 끝 검사.
  - stdout을 문자열로 받는 시간(프로세스 pipe 읽기·UTF-16 변환)과 `CheckEditorOnlyPlacement`·`CompareVariants`.
  - clang-format 프로세스 수와 그 합 시간.
- `meta-report.json`(형식 판 2)은 모듈마다 위 값을 싣고, 단계 끝에 **모듈 DAG 임계 경로**(MCS4의 간선 규칙, 모듈 벽시계 시간 가중)를 `criticalPathMilliseconds`와 경로 모듈 목록으로 적는다. MCS4의 기대치가 된다.
- 결과로 MCS3의 세부(스트리밍 범위·순회 합치기·알고리즘 수정)를 정하고 이 문서를 개정한다.

## 4. MCS1 — clang-format 묶음 실행(format 158.8초)

- MetaCompiler는 서식 전 생성물을 시스템 임시 디렉터리 아래 `rocks-fmt-<id>/`에 쓴다(구현 때 바꿈 — 출력 루트 옆에 두었더니 작업 사본 경로가 길어 clang-format이 260자 언저리 경로의 목록을 읽지 못하고 표준 입력으로 넘어갔다. 경로가 240자를 넘으면 실행 전에 RMC3100). 파일은 순번 디렉터리 안의 `Metadata.h`·`Metadata.cpp`다(`<임시>/000123/Metadata.h`) — 예전 표준 입력 방식의 `--assume-filename`과 같은 이름이라 서식 결과가 같고, 경로 길이가 생성물 깊이에 따라 늘지 않는다. 순번 → 생성물 대응은 메모리에 둔다.
- 파일 목록을 `k = min(--jobs, 파일 수 / MinFilesPerFormatBatch)`(최소 1)개 묶음으로 나눠 묶음마다 `clang-format --style=file:<.clang-format> -i --files=<목록 파일>`을 동시에 띄운다. 묶음은 파일 크기 합이 고르도록 큰 파일부터 나눈다(결정적 — 크기 같으면 경로 순).
- 서식 결과를 읽어 지금처럼 `\r\n` → `\n`으로 바꾸고 생성물 순서대로 담는다. 임시 디렉터리는 끝나면 지운다.
- 오류: 어느 묶음이든 종료 코드가 0이 아니거나 stderr에 `warning:`이 있으면 RMC3100이다. 메시지에 clang-format stderr(순번 파일 경로가 들어 있다)를 싣고, 순번을 생성물 경로로 바꿔 함께 적는다. 결과 파일이 없거나 비면 그 생성물 이름으로 RMC3100이다. `-i`는 묶음 중간 실패 때 앞 파일이 이미 바뀌어 있으므로, 어느 묶음이든 실패하면 모든 묶음의 결과를 쓰지 않고 실행 전체가 실패한다(생성물은 게시되지 않는다).
- 의존 기록: 임시 디렉터리는 `recorder.Exclude`로 뺀다(clang-format은 depfile을 내지 않으므로 의존 기록에 들어갈 경로도 없다).
- `--version` 확인: Cli가 `--clang-format`을 넘기면 Cli가 그 판을 이미 확인했다(MetadataSession이 세션마다 한 번, 실행 파일 해시는 메타 key에 든다). MetaCompiler는 스스로 찾은 경우(단독 실행)만 판을 확인한다.
- 기대: 1.2절 비율(20.5 → 2.9초)이면 format 158.8초 → 약 25초. MaterialSchema 25.7 → 약 4초.
- 시험: 생성물 byte 동일(원칙 1), 묶음 하나 실패 시 RMC3100과 파일 이름, 파일 하나뿐인 모듈(Config 4개)도 같은 경로, 임시 디렉터리가 남지 않음, 의존 기록에 임시 경로가 없음.

## 5. MCS2 — 게임 조합 생략(game-ast 416.6초 중 242.4초)

게임 조합은 EditorOnly 멤버를 `#if ROCKS_WITH_EDITOR_DATA` 밖에서 쓰지 않았는지(RMC2503)와 두 변형의 리플렉션 선언이 같은지를 본다. 두 변형의 **전처리 결과가 같으면** clang AST도 같으므로 게임 조합 실행·해석·비교는 결과가 정해져 있다. 그 경우만 건너뛴다(추정이 아니라 동치 조건).

- 판정 입력: 본 clang 실행의 depfile(MetaCompiler가 이미 의존 기록용으로 강제해 받는다 — `-MD`)이 나열한 모든 파일과 정의 헤더(`--definitions-header`). 툴체인 소유 파일도 본다(표준 헤더도 어휘 검사 비용이 작다). 본 변형 depfile로 충분한 이유: 게임 변형에서만 include되는 파일이 있다면 그 `#include`를 감싼 조건 지시문이 두 식별자를 쓰고, 그 지시문은 본 변형에서도 열린 파일 안에 있다(그 조건이 아래 평가에서 갈래가 갈리므로 실행된다). 강제 include(`-include`)·정의 헤더도 depfile에 나오는지 시험으로 고정한다.
- **변형 중립 파일**: 어휘 검사(MCD2)에서 식별자 `ROCKS_WITH_EDITOR`·`ROCKS_WITH_EDITOR_DATA`가 다음 자리에만 나온다.
  - 주석, 문자열·문자 리터럴(raw string 포함) 안.
  - **두 변형에서 같은 갈래가 선택되는 조건 지시문**: 그 식별자를 쓰는 `#if`/`#elif` 사슬을 두 변형의 값 대입으로 평가해 선택되는 갈래가 같다. 대입은 명령줄 `-D` 값이다(두 식별자는 각 변형 값, 나머지 `ROCKS_WITH_*`는 두 변형에 같은 값). 평가기는 작은 `#if` 식 평가기다(정수 리터럴, `defined`, `!`·`&&`·`||`, 비교, 괄호). 대입에 없는 식별자나 함수형 매크로가 식에 나오면 판정 불가 — 중립이 아니다. 예: `Compiler.h` 159–174행은 두 변형 모두 모든 조건이 거짓이라 중립이다. 에디터 전용 헤더의 `#if !ROCKS_WITH_EDITOR_DATA` / `#error`는 게임 변형에서만 참이라 중립이 아니고(실행 — 지금처럼 RMC2503), 진단이 그대로 남는다.
  - 지시문은 줄 이음(`\`)을 이은 논리 줄 단위로 읽는다(`Compiler.h`의 조건이 여러 줄이다).
- **중립이 아닌 경우**(하나라도 있으면 게임 조합을 돌린다): 그 식별자가 다른 지시문(`#ifdef`·`#ifndef`·`#define` 본문·`#undef` 등)이나 코드에 나온다. 위 평가에서 갈래가 갈린다.
- **불확실은 모두 "중립 아님"이다**(오판은 늘 실행 쪽으로). 어휘 검사기가 코드를 주석·리터럴로 잘못 분류하면 생략이 틀리므로, 확정할 수 없는 구성은 모두 실행한다: 닫히지 않은 문자열·문자 리터럴·블록 주석, 알 수 없는 리터럴 접두, raw string 구분자 불일치, 식별자 조각 `ROCKS_WITH`와 `##` 연결이 같은 지시문에 있음, 줄 이음으로 끊긴 식별자, 읽을 수 없는 파일. 어휘 규칙은 C++ 번역 단계 1–3을 따른다: 줄 이음을 먼저 잇고(그래서 `// …\` 다음 줄은 주석이다), 숫자 구분자(`1'000`)는 문자 리터럴이 아니며, 문자 리터럴 `'"'`·`'\''`, raw string `R"x( … )" … )x"`, 접두 `u8`·`u`·`U`·`L`·`u8R` 등을 인식한다.
- 명령줄: 두 변형의 인자 차이는 `GameVariantArgument`가 바꾸는 두 정의뿐이다(`CompilerDriver.cs:946`). 다른 `-D`가 이 둘에서 파생되지 않는다(빌드가 직접 넘긴다). 이 전제를 단언한다 — 두 인자 목록의 차이가 정확히 그 두 항목이 아니면 생략하지 않고 원인을 적는다. 정의 헤더(`--definitions-header`)가 두 식별자를 `#define`하면 게임 변형 자체가 무의미해지는 계약 위반이므로(명령줄 값이 덮이지 않는다) 생략 여부와 상관없이 RMC 오류로 거부한다.
- 생략하면 `CompareVariants`도 하지 않는다(같은 AST의 비교). RMC2502(EditorOnly 필드와 블록 위치 일치)는 본 AST 검사라 그대로 돈다. 중립이면 `#if ROCKS_WITH_EDITOR_DATA` 블록이 없으므로 EditorOnly 필드도 없다.
- 보고: phase report에 `gameVariant`를 적는다. `{"ran": false, "reason": "variant-neutral", "files": N}` 또는 `{"ran": true, "reason": "editor conditional", "file": "<처음 걸린 파일>", "line": L}`.
- 어휘 검사 결과는 한 실행 안에서 파일 경로별로 한 번만 잰다. 판정은 실행마다 새로 한다(메타 key·의존 기록이 이미 그 파일들의 내용을 담는다 — 생략 여부가 바뀌면 그 모듈은 어차피 다시 돈다).
- 기대: 1.3절 — 23개 모듈, 242.4초. MaterialSchema 92.7 → 0초.
- 시험(Rocks.MetaCompiler 시험, 양성·음성):
  - 중립 모듈 → 생략, 생략을 끈 실행(MCD4)과 생성물 byte 동일.
  - 의존 헤더 하나에 `#if ROCKS_WITH_EDITOR_DATA` 선언 → 실행.
  - 주석·문자열에만 이름 → 생략.
  - 두 변형 모두 거짓인 값 검사(`#if ROCKS_WITH_EDITOR != 0 && ROCKS_WITH_EDITOR != 1` / `#error`) → 생략.
  - `#if !ROCKS_WITH_EDITOR_DATA` / `#error "editor only"`(게임 변형에서만 참) → 실행, 게임 변형 RMC2503 진단이 그대로 남음. `#if ROCKS_WITH_EDITOR` 갈래에 선언 하나 → 실행.
  - 대입에 없는 식별자가 섞인 조건(`#if ROCKS_WITH_EDITOR && SOME_OTHER`) → 실행.
  - `#define X ROCKS_WITH_EDITOR` → 실행. `ROCKS_WITH ## _EDITOR` 연결 → 실행.
  - 줄 이음으로 끊긴 이름 → 실행. `// 주석 \` 다음 줄의 이름 → 생략(주석).
  - 숫자 구분자 `1'000` 뒤 코드의 `ROCKS_WITH_EDITOR` → 실행. 문자 리터럴 `'"'` 뒤 코드의 이름 → 실행. raw string `R"x()")x"` 뒤 코드의 이름 → 실행. 닫히지 않은 문자열 → 실행.
  - 정의 헤더가 `ROCKS_WITH_EDITOR`를 정의 → 오류. 강제 include 파일 안의 조건 → 판정 입력에 듦.
  - 생략된 모듈에서도 RMC2502 위반은 그대로 잡힘.
  - EditorOnly 멤버를 블록 밖에서 쓰는 헤더(RMC2503 음성 시험)는 그 헤더가 블록을 가지므로 실행되어 지금처럼 거부됨.

## 6. MCS3 — AST 해석 축소(parse 380.8초 + 남은 game-ast 해석)

방식의 세부는 MCS0 결과로 확정한다. 지금 알려진 구조 비용과 후보는 다음이다.

- 지금 구조: clang stdout 전체를 `string`(UTF-16)으로 받고 → `JsonDocument.Parse`가 UTF-8로 다시 바꿔 전체 DOM을 만들고 → 그 DOM을 6번 재귀 순회한다. JSON에는 모듈 헤더가 include한 Core·표준 라이브러리 선언이 모두 들어 있다. 모듈이 쓰는 노드는 일부다(MCS0이 비율을 잰다).
- **(a) byte 그대로 받기**: `ClangInvocation`이 stdout을 UTF-8 byte 버퍼(`ArrayPool` 기반, 크기 미리 모름 → 늘어나는 segment)로 받는다. UTF-16 문자열과 변환이 없어진다. 메모리도 절반 이하.
- **(b) 한 번의 스트리밍 순회로 필요한 부분만 DOM**: `Utf8JsonReader`로 `TranslationUnitDecl.inner`를 앞에서부터 읽는다.
  - 위치가 모듈 입력 파일인 최상위 선언(이름공간은 안으로 내려가 자식 단위로 본다)은 그 부분만 `JsonDocument`로 만든다.
  - 나머지 subtree는 DOM을 만들지 않고 token만 지나간다. 그 안의 위치 객체는 계속 따라간다 — clang JSON은 직전 위치와 같은 파일이면 `file`을 생략하므로 건너뛴 부분도 상태를 갱신해야 한다. 규칙은 지금 `IndexLocations`·`UpdateSerializedFile`(`ClangAstParser.Locations.cs:59–124`)과 **같아야 한다**: `includedFrom` 안의 `file`은 상태에 넣지 않고, `offset`이 있는 모든 객체(`loc`, `spellingLoc`·`expansionLoc`, `range`의 `begin`·`end`)는 갱신한다. 두 구현이 갈라지지 않도록 한 규칙 함수를 DOM 경로와 스트리밍 경로가 함께 쓴다.
  - 건너뛴 subtree 중 레코드는 정규 이름, byte 범위, 시작 시점의 파일 생략 상태만 색인한다. 색인 대상은 지금 `IndexRecords`·`IndexClosure`가 내려가는 모든 자리다 — 최상위·이름공간뿐 아니라 `LinkageSpecDecl` 안, 클래스 템플릿과 그 특수화(`ClassTemplateSpecializationDecl`), 중첩 레코드. base 해석·닫힘이 다른 헤더의 레코드를 요구하면 그때 그 범위만 `JsonDocument`로 만든다(지연 구체화).
- **(c) 순회 합치기**: 모듈 subtree에 대한 `IndexLocations`·`BindPrefixMarkers`·`ValidateAnnotationPlacement`를 한 순회로 합친다(서로 독립인 검사만 — 순서 의존은 MCS0에서 확인).
- **(d) 알고리즘 수정**: MCS0 구간 측정이 특정 순회의 초선형 비용을 보이면(예: 노드마다 선형 탐색) 그것부터 고친다.
- 게임 조합이 남는 모듈(14개)의 두 번째 해석은 `CompareVariants`가 모듈이 선언한 타입만 비교하므로 (b)에서 지연 색인도 필요 없다 — 모듈 subtree만 만든다.
- 진단 위치: 모든 RMC 진단의 파일·줄은 지금과 같아야 한다(파일 생략 상태가 건너뛴 subtree를 거쳐도 맞아야 한다 — 시험으로 고정).
- 기대(MCS0 뒤 확정): 해석 시간이 모듈 자기 선언 크기에 비례. 목표는 MaterialSchema `parse` 93.5 → 10초 안, 전체 `parse` 380.8 → 60초 안. 최대 working set 4.3 GB → 1 GB 안(MCS4 동시 수를 늘린다).
- 시험: 생성물 byte 동일(원칙 1), 모든 MetaCompiler golden·음성 시험 그대로, 건너뛴 subtree가 파일을 바꾼 뒤의 생략 위치 해석(작은 고정 JSON — `includedFrom`·매크로 `spellingLoc`/`expansionLoc`·`range`가 섞인 경우), 지연 구체화된 base·닫힘 레코드(`extern "C++"` 안, 템플릿 특수화, 중첩 레코드).

## 7. MCS4 — 모듈 병렬(MI3, 모듈 합 1,149.5초 → 임계 경로)

BuildReuse 2.9절 그대로 구현한다. MCS1–MCS3 뒤에 두는 이유: 모듈당 메모리(MCS3)가 줄어야 동시 수를 늘릴 수 있고, 임계 경로의 모듈(MaterialSchema)이 줄어야 병렬의 하한이 내려간다.

- DAG 간선: `--import`로 받는 모듈 ∪ `--include-dir`가 가리키는 생성 루트의 소유 모듈.
- 동시 수 `k = min(--jobs, 가용 물리 메모리의 절반 / 가장 큰 모듈 최대 working set)`. 모듈별 최대 working set은 지난 실행의 값을 메타 기록(`meta-cache.json`의 그 action 기록)에 함께 저장해 쓴다. 기록이 없는 모듈(처음 빌드)은 MetaCompiler 판(도구 ID)별 상수 `FirstRunWorkingSetEstimate`(MCS3 뒤 측정한 최대값)로 셈한다 — 처음 빌드도 직렬이 아니다. 모듈 안 검증·서식 병렬은 `max(1, jobs / k)`.
- on 모드의 건너뛴 모듈(게시본 → stage 복사)도 DAG 노드다. 소비 모듈의 판정은 모든 선행 노드가 끝난 뒤에 한다(gate — `stagePairs`가 선행 모듈의 stage를 담아야 key가 맞는다).
- 결정적 출력: 모듈 결과 줄과 보고는 의존 순서(지금의 차례)로 모아 낸다. 한 모듈이 실패하면 새 모듈을 시작하지 않고, 실행 중인 모듈을 기다린 뒤 실패를 의존 순서로 모두 알린다. 게시는 지금처럼 단계 끝에 한 번이다.
- 기대: MCS0의 `criticalPathMilliseconds`. 지금 값으로도 하한은 MaterialSchema 234.3초 + 그 선행 모듈이다. MCS1–MCS3 뒤 MaterialSchema는 약 35초(ast 1.4 + parse ≤10 + format ≈4 + validate 15.1 + write 3.2 + probes 0.4 — 추정).
- 시험: BuildReuse T5-13(gate·출력 순서·두 모듈 실패 순서), on에서 건너뛴 선행 모듈 뒤의 소비 모듈 key가 차례 실행과 같음.

## 8. MCS5 — 전체 측정과 보고

세 시나리오를 단계마다(MCS1·MCS2·MCS3·MCS4 끝) 잰다. 같은 기계, 다른 빌드가 돌지 않을 때, 같은 작업 사본이다.

| 시나리오 | 조작 | 재는 값 |
|---|---|---|
| S1 첫 빌드 | `ROCKS_META_INCREMENTAL=shadow`(모든 모듈 실행), EngineModular | 메타 단계 벽시계, 단계별 합, 상위 모듈 |
| S2 넓은 헤더 변경 | Core 공개 헤더(예: `Meta/TypeSchema.h`) 한 줄, on | 다시 도는 모듈 수와 메타 단계 벽시계 |
| S3 무변경 | on | 메타 단계 벽시계(판정·복사 비용) |

- S3에서 hit 모듈 게시본 → stage 복사(BuildReuse 2.7절 "on 구현")가 눈에 띄면 지연 복사로 바꾼다: 복사는 그 stage를 MetaCompiler가 읽을 miss 소비 모듈이 처음 나왔을 때 그 선행 모듈만 하고, 그 전의 key 계산은 Redirect가 게시 경로를 그대로 가리킨다(같은 내용 해시). **구현했다(2027-01-02, BuildReuse 9.10절).** 복사가 4.5초였다. key가 읽는 것은 Redirect가 아니라 건너뛴 모듈의 descriptor 목록으로 정한다.

### 8.1 측정 기록

| 날짜 | 단계 | S1(초) | S2(초) | S3(초) | 비고 |
|---|---|---|---|---|---|
| 2026-12-01 | 기준(shadow, 개선 전) | 1,190.9 | — | — | 1.1절 |
| 2026-12-01 | MCS0 계측(개선 없음) | 883.1 | — | — | 1.4절 — 같은 조건 재측정(모듈 합 851.7초, 기계 부하 차) |
| 2026-12-01 | MCS1 + 경로 정규화 기억 | 527.8 | — | — | 모듈 합 494.0초, 임계 경로 303.4 → 110.9초, `canonicalPath` 291.2 → 0.8초, clang-format 140.4 → 55.3초, MaterialSchema 150.4 → 22.0초 |

## 9. 결정

| 번호 | 결정 | 근거 |
|---|---|---|
| MCD1 | (개정 3에서 바뀜 — MCS2·MCS3 폐기, MCD9) 순서는 MCS0 → MCS1 → MCS2 → MCS3 → MCS4 → MCS5 | MCS1·MCS2는 작고 확실하다(측정 1.2·1.3절). MCS3은 MCS0 자료로 방식을 정한다. MCS4는 메모리·임계 경로가 줄어든 뒤가 효과가 크다 |
| MCD2 | 게임 조합 생략은 depfile 전체에 대한 어휘 검사(주석·리터럴 제거)와 두 변형 값 대입의 `#if` 평가(같은 갈래 선택)로 판정하고, 불확실은 모두 실행한다 | 전처리 결과 동치를 보장하는 싼 조건. 파일 수준 문자열 검사는 생략이 0개(1.3절). `#error`만 담은 갈래라도 게임 변형에서만 참이면 진단이 달라지므로 "갈래 내용"이 아니라 "선택된 갈래"로 본다 |
| MCD3 | clang-format은 임시 디렉터리 + `--files` 묶음 + `--jobs` 병렬 | stdin은 프로세스당 파일 하나. 기동 비용과 서식 작업을 함께 줄인다(1.2절 7배) |
| MCD4 | MetaCompiler 옵션 `--game-variant=always`(시험·조사용)만 둔다. 빌드는 넘기지 않는다 | 생략 결과와 강제 실행 결과의 byte 동일을 시험한다. 다른 대체 경로는 두지 않는다 |
| MCD5 | AST 해석은 byte 버퍼 + 스트리밍 순회 + 지연 구체화를 기본 후보로 하고, MCS0 측정으로 확정한다 | clang은 1.4초인데 해석이 93.5초 — 원인을 재서 고친다 |
| MCD6 | clang-format `--version`은 Cli가 세션마다 한 번 확인하고, `--clang-format`을 받은 MetaCompiler는 다시 확인하지 않는다 | 실행 파일 해시가 메타 key에 들고 Cli가 그 경로를 정한다 |
| MCD7 | 모든 단계의 완료 조건은 생성물·진단 byte 동일 | 메타 증분 기록과 shadow 비교가 생성물 동일을 전제로 한다 |
| MCD8 | phase report·meta-report 형식 판을 2로 올린다(필드 추가) | 하위 호환 없음 — 읽는 쪽(Cli·측정 스크립트)을 함께 바꾼다 |

| MCD9 | (개정 3) clang AST JSON 경로를 UHT식 자체 헤더 파서로 바꾼다(별도 설계). MCS2·MCS3은 하지 않고, 전환 전까지는 MCS1과 경로 정규화 기억(실행 단위 — `MetaRunRecorder.CanonicalPaths`, 키는 철자 그대로)만 넣는다 | 사용자 결정. 모듈 자기 노드가 2.8%뿐인 전체 덤프를 해석하는 구조 자체가 비용의 근원이고, clang 판별 철자 문제(ClangVersionSupport)도 함께 없어진다 |

## 10. 버린 대안

- **clang을 버리고 자체 헤더 파서(UHT 방식)**: 정규 형식·base·닫힘·형질 판단을 clang 의미 분석에 기댄다(ReflectionFoundations, ClangVersionSupport). 다시 만드는 비용과 위험이 개선보다 크다.
- **clang 플러그인·libTooling으로 필요한 선언만 직접 덤프**: JSON이 아예 작아지지만 C++ 플러그인이 clang 판에 묶이고(Clang 21·22 모두 지원 중) 툴체인 배포가 늘어난다. MCS3 뒤에도 해석이 크면 다시 본다.
- **`-ast-dump-filter`로 JSON 줄이기**: 이름 필터라 파일 단위로 거를 수 없고, 다른 헤더의 base·닫힘 레코드를 놓친다.
- **두 변형을 `-E`로 전처리해 비교한 뒤 생략**: 전처리 두 번 비용이 들고, 같지 않으면 결국 게임 조합을 돈다. 어휘 검사 + `#if` 평가(MCD2)는 더 싸고, 판정할 수 있는 경우에는 같은 동치를 준다(판정할 수 없으면 실행하므로 안전 쪽이다).
- **emitter가 서식까지 직접 내고 clang-format을 없앰**: 저장소 `.clang-format`과 어긋날 위험이 계속 생긴다. 묶음 실행으로 남는 비용(약 25초)이 작다.
- **게임 조합을 빌드 대상에 따라 끔**(예: Editor 타깃만 빌드할 때): 같은 생성물을 게임 타깃도 쓰므로 검사를 빼면 게임 빌드에서야 오류가 난다.
