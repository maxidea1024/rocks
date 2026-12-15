## 7. 번역 파일과 도구

번역 데이터는 두 형태다. **저장소 형태**(JSON5, 7.1–7.2절)는 엔진과 개발자가 쓰고 diff·병합하는 정본이다. **번역자 형태**(PO·XLIFF·CSV, 7.5절)는 번역자가 쓰는 작업 단위다. 번역자는 보통 JSON5를 직접 고치지 않는다. 고칠 수는 있지만(작은 팀, 개발자 겸 번역자) 같은 검사(7.9절)를 거치고 7.8절 미리보기로 바로 확인한다.

명령은 모두 `RocksCommandlet text-<동작>`이다. 이 문서의 다른 장에서 "`text-check`"처럼 줄여 쓴다.

### 7.1 위치

| 내용 | 파일 |
|---|---|
| 코드·스크립트 문구 | `<루트>/Content/Localization/<언어>/<모듈>.json5` |
| 메타데이터(에디터) | `<루트>/Content/Localization/<언어>/Meta/<모듈>.json5` |
| 에셋 문구 | `<루트>/Content/Localization/<언어>/Assets/<Content 아래 첫 폴더>.json5` |
| 승인된 경고·버린 번역 | `<루트>/Content/Localization/<언어>/Waivers.json5`, `Retired.json5` |

- `<루트>`는 엔진(`Engine`), 프로젝트, 플러그인마다 하나다. 문구는 그 문구를 쓴 모듈·에셋이 속한 루트에 둔다.
- 언어 폴더 이름은 정규화한 BCP 47 태그다(8.2절 — `ko`, `ko-KR`, `ja`, `zh-Hans`, `pt-BR`). 원문 언어 폴더는 `en`이다.
- 원문 언어 파일(`en/...`)은 그 모듈의 문구 전체 목록이고, 도구가 채우는 문맥(원문·메모·인자·글자 수 한도)이 여기에만 있다. 리뷰어는 이 파일의 diff로 새 문구를 본다. 언어별 파일에는 번역 몫만 있다(7.2절). 그래서 문구 하나를 바꿔도 언어 파일들이 흔들리지 않는다.
- 한 키가 여러 모듈에서 쓰이면(같은 원문) 모듈 이름 순으로 첫 모듈 파일에 한 번만 둔다.
- 에셋 문구는 Content 아래 첫 폴더 단위로 나눈다(파일 하나에 프로젝트 전체가 몰려 병합 충돌이 나지 않게).

### 7.2 형식

```json5
// Engine/Content/Localization/en/ToolElements.json5 — 원문 언어 파일(도구만 쓴다)
{
  format: 1,
  culture: "en",
  domain: "ToolElements",
  texts: {
    "Transform.Copy": { source: "Copy" },
    "File.Open": { source: "Open", note: "Verb. Opens a file." },
    "Asset.DeleteConfirm": {
      source: "Delete {Count, plural, one {# asset} other {# assets}}?",
      args: { Count: "number" },
    },
    "Hud.Ok": { source: "OK", note: "Confirm button on the pause menu.", maxChars: 8 },
  },
}
```

```json5
// Engine/Content/Localization/ko/ToolElements.json5 — 언어 파일(번역 몫)
{
  format: 1,
  culture: "ko",
  domain: "ToolElements",
  texts: {
    "Transform.Copy": { text: "복사", translatedFrom: "Copy", state: "translated", accepted: "9c2e41f0" },
    "Asset.DeleteConfirm": {
      text: "에셋 {Count}개를 삭제할까요?",
      translatedFrom: "Delete {Count, plural, one {# asset} other {# assets}}?",
      state: "reviewed",
      accepted: "51b07d2a",
    },
    // 낡음: 원문이 바뀌었는데 번역은 옛 원문 기준
    "Shell.ExitToolTip": { text: "에디터를 닫습니다.", translatedFrom: "Close the editor.", state: "needs-review", accepted: "0d4a9e13" },
    // 새 문구: 아직 번역 없음
    "ColorTheme.Empty": { state: "new" },
  },
}
```

- `translatedFrom`은 번역할 때의 원문이다. **낡음** = `translatedFrom`이 지금 원문과 다름. 도구가 `state`를 `needs-review`로 바꾼다. 실행 중에는 원문을 보이고 Warning을 남긴다(LD4 — 뜻이 바뀐 원문 위에 옛 번역이 보이지 않게). catalog에는 revision을 `translatedFrom`에서 계산해 넣으므로 `ResolveText`의 stale 규칙이 그대로 동작한다.
- `state`: `new`(번역 없음) · `translated` · `reviewed`(검수 끝) · `needs-review`(원문이 바뀜). 
- `text`·`translatedFrom`·`state`·`accepted`는 가져오기(7.5절)·`text-accept`가 채운다. `accepted`는 확정한 그때 `text`의 짧은 해시다.
- **손으로 고친 번역**은 도구가 알아낸다: `text`의 해시가 `accepted`와 다르면(또는 `accepted`가 없으면) "확정 전"이다. 번역자가 다른 필드를 건드릴 필요가 없다. 확정 전 항목은 개발 빌드 미리보기에서 보이고(7.8절), `text-accept`가 확정하며, 쿠킹·`--strict`는 받지 않는다.
- 에셋 문구 항목의 키는 TextId Guid 문자열이고, 원문 언어 파일에 `asset`(에셋 id와 경로)·`field`(필드 경로)를 문맥으로 적는다. 메타데이터 항목의 키도 TextId이고 사람이 읽는 경로를 문맥으로 적는다(6.2절).
- 코드의 `파일:행`(쓰인 자리)은 저장소 파일에 적지 않는다. 코드 위쪽만 고쳐도 파일이 흔들리기 때문이다. 내보낼 때(7.5절) 계산해 넣는다.
- 파일은 [JSON5](../ConfigSystem.ko.md) 파서로 읽는다. 키 순서는 도구가 정렬해 쓴다(diff 안정).

**실행 중 읽기**(`TextCatalog` 모듈 `ReadCultureCatalog` — `TextCatalog/CatalogFiles.h`, LZ3c1). 개발 빌드(에디터·Sandbox·게임 개발 빌드)가 JSON5를 바로 읽어 언어 폴더 하나의 `CatalogSnapshot`을 만든다(출시 빌드는 이진 catalog — 7.6절).

- 입력: Localization 폴더 목록(`<루트>/Content/Localization` — 엔진·프로젝트·플러그인, 앞이 먼저), 언어 폴더 태그 하나(`CultureTag` — 8.2절 폴더 고르기의 결과), 읽기 방식. 모든 루트의 원문 언어 폴더(`SourceCultureFolder` = `en`)를 먼저 읽어 키로 합친 뒤(플러그인·프로젝트 언어 파일이 다른 루트의 키를 번역할 수 있게), 모든 루트의 그 언어 폴더를 읽는다. 폴더 안은 `*.json5`(확장자 대소문자 구분)를 이름 순으로 읽는다. 언어 폴더의 도구 파일 `Retired.json5`·`Waivers.json5`(7.1절 — `TextCatalogRetiredStem`·`TextCatalogWaiversStem`, 대소문자 무시)는 읽지 않는다(LZ3h2). 하위 폴더(`Meta`·`Assets`)는 LZ5에서 읽는다. 폴더가 없는 루트는 그 몫이 빈 것이다(번역이 없는 플러그인은 정상). 폴더 이름은 정규화한 태그 그대로다(7.1절 — 다르게 적은 폴더는 찾지 않으므로 TextService(LZ3d1)가 폴더를 열거할 때 Warning으로 알린다. 대소문자만 다른 폴더는 대소문자를 가리지 않는 파일 시스템에서 읽히므로 Error로 실패시킨다 — 8.3절). 원문 언어 폴더를 언어 폴더로 넘기면 InvalidArgument다(원문 언어는 catalog가 없다 — 지역 변형 `en-US`는 따로 번역하는 언어 폴더다). 빈 루트 경로도 InvalidArgument다. 키는 코드 문구 키다(TextId = `CodeKeyTextId(키)` — 에셋·메타데이터 키는 LZ5).
- 파일 머리: `format`은 1, `culture`는 폴더 태그와 정규화해 같고, `domain`은 파일 이름(`.json5` 뺀 것)과 같아야 한다. `texts`는 객체다. 다른 최상위 필드는 없다. 하나라도 어기거나, JSON5 문법 오류이거나, 같은 키가 두 번이거나(JSON5 파서가 오류로 본다 — 그래서 실행 중 읽기는 그 파일 전체를 거부한다. 7.9절 가져오기는 항목 둘만 거부한다), 파일이 `MaxTextCatalogFileBytes`(64 MiB)를 넘으면 그 파일 전체를 거부하고 Error 진단을 낸다. 목록을 만든 뒤 읽기 전에 사라진 파일은 Warning 진단이다.
- 원문 항목: `source`(문자열, 필수)·`note`(문자열)·`args`(이름 → `"number"`·`"text"`)·`maxChars`(1 이상 정수)·`asset`·`field`(에셋 문맥 — LZ5). 다른 필드, 틀린 형식(`args` 값이 `number`·`text`가 아님, `maxChars`가 정수가 아님 등), 빈 키, 객체가 아닌 항목, 서식 문법에 어긋난 `source`(5.2절), 원문 서식의 사용과 어긋난 `args` 선언(`text` 선언을 number·plural·selectordinal에, `number` 선언을 select에 씀 — 번역 탓으로 돌아가지 않게)은 그 항목을 거부한다. 같은 키가 여러 원문 파일·루트에 있으면 원문·`args` 선언(이름·형식 집합)·`maxChars`가 모두 같을 때만 하나로 합치고, 다르면 읽기 전체가 AlreadyExists다(4.3절 — 같은 TextId 다른 원문, Error 로그에 두 파일. 메모는 비교하지 않는다 — `text-check` 몫).
- 언어 항목: `text`·`translatedFrom`·`state`·`accepted`(모두 문자열). `state`는 `new`·`translated`·`reviewed`·`needs-review`만이다. `text`가 없으면(보통 `state: new`) 항목이 없다 — 원문이 보이고 해석이 missing을 센다. 그 항목을 거부하는 경우: 원문 파일에 없는 키(`state: new`뿐인 항목도 — 원문 항목이 거부된 키는 그 원인을 적은 진단), 다른 필드, 문자열이 아닌 필드, 빈 키, 객체가 아닌 항목, 알 수 없는 state, `state: new`인데 `text`가 있음, `text`가 있는데 `translatedFrom`이 없음, 같은 키가 언어 파일 둘 이상(루트 사이 포함)에 있음(모두 거부).
- 확정: `TextAcceptanceHash(text)`는 BLAKE3의 앞 8 hex(소문자)다. `accepted`가 이것과 같으면 확정 항목이고 revision은 `CodeTextSourceRevision(translatedFrom)`이다(원문이 그사이 바뀌었으면 해석이 stale로 원문을 보인다 — LD4). 다르거나 없으면 확정 전 항목이다. 읽기 방식 `Preview`(개발 빌드 미리보기 — 7.8절)는 확정 전 항목을 지금 원문의 revision으로 넣어 바로 보인다. `Accepted`(도구·쿠킹 입력)는 넣지 않고 Warning 진단을 낸다.
- 항목 검사: 넣을 항목 가운데 지금 원문 기준인 것(확정 항목은 `translatedFrom`이 지금 원문과 같은 것, `Preview`의 확정 전 항목)은 7.9절 "실행 중 항목 검사"를 거친다. 오류가 하나라도 있으면 그 항목은 넣지 않는다(원문이 보인다). 발견마다 진단을 낸다(위치는 그 항목의 `text` 필드). 낡은 확정 항목은 어차피 원문이 보이므로 검사하지 않는다(낡음 보고는 `text-check`). 이 판단은 원문 언어 파일이 코드와 같다는 전제다(text-sync를 돌린 상태 — 7.4절이 CI에서 확인).
- 결과: `CatalogSnapshot`(culture는 폴더 태그, revision은 TextCatalog의 프로세스 전역 계수에서 새로)과 진단 목록. 진단마다 severity·파일·행·열(파일 전체에 대한 진단은 0·0)·영어 메시지다. 순서는 원문 파일 읽기 → 언어 파일 읽기 → 키 판정(언어 항목 순 — 항목마다 항목 검사 진단 또는 원문에 없는 키·언어 파일 사이 중복·확정 전 진단)이다. 로그와 화면 알림은 부르는 쪽(TextService — LZ3d)이 한다. 진단은 `MaxTextCatalogDiagnostics`(1024)까지 담고 넘친 수를 따로 센다.
- 오류: 빈 언어 태그·원문 언어 폴더 InvalidArgument, 출처가 다른 같은 키 AlreadyExists, 파일 읽기 실패(없음 제외) 그 오류, 항목 수가 `MaxCatalogEntries`를 넘거나 번역 byte 합이 `MaxCatalogBytes`를 넘음 CapacityExceeded. 항목·파일 거부는 오류가 아니라 진단이다(나머지는 읽는다).

### 7.3 text-sync

`RocksCommandlet text-sync [--project <경로>]`

1. **C++ 소스**: 빌드 그래프의 모듈 소스 폴더에서 `.h`·`.cpp`·`.inl`을 읽는다. 주석·문자열·raw 문자열을 건너뛰는 작은 lexer로 식별자 `Loc`·`Invariant` 뒤 `(`를 찾는다. 앞 토큰이 `.`·`->`이거나 `rocks::`가 아닌 `::`이면 다른 이름이다(멤버 함수, 다른 namespace의 `Loc`). 인자의 문자열 리터럴(이웃 리터럴 이어붙이기·이스케이프 포함)과 `LocInfo` 지정 초기화를 읽는다. 리터럴이 아닌 인자는 파일·행과 함께 오류다. 매크로가 `Loc` 호출을 감싼 경우도 오류다(lexer가 매크로 본문의 `Loc`을 찾으면 보고). `Invariant`는 목록(7.4절 `--invariants`)에만 넣는다.
2. **Sparks**: SparksCompiler의 Loc 목록 API(6.3절).
3. **메타데이터**: 리플렉션 등록부(6.2절, 에디터 모듈을 로드한 commandlet).
4. **에셋**: 에셋 등록부의 `Text` 필드 가운데 에셋 문구(Localized)만(6.4절). CodeLiteral·Invariant는 모으지 않는다.
5. 모은 문구로 원문 언어 파일을 다시 쓰고, 각 언어 파일에 새 키를 `state: new`로 넣고, 원문이 바뀐 항목의 `state`를 `needs-review`로 바꾸고, 없어진 키를 뺀다.
6. **키 이름 변경 추적**: 같은 모듈에서 없어진 키와 새 키가 원문이 같고 **서로 하나씩만** 있으면 번역을 새 키로 옮기고 `state: needs-review`로 둔다(확인 요청). 같은 원문이 여럿이면 옮기지 않는다(잘못 엮이지 않게).
7. 옮기지 못한 없어진 키의 번역은 `Retired.json5`에 날짜와 함께 옮긴다. 같은 원문의 키가 나중에 생기면 그 번역을 후보로 되살린다(`state: needs-review`).

text-sync는 결정적이다(같은 입력 → 같은 파일 byte). 개발자가 문구를 바꾼 커밋에 원문 언어 파일 변경을 함께 넣는다(7.4절 검사가 CI에서 확인).

**LZ3h 구현 규칙**(`LocalizationTools` — Developer 모듈, LZ3h1–LZ3h3, 등록부 채우기는 TextCatalog — LZ3h4).

- **루트와 모듈 찾기**(LZ3h3). 빌드 규칙은 C#이라 commandlet이 평가할 수 없으므로 정책 검사와 같은 폴더 규칙을 쓴다: `<폴더 이름>.Build.cs`가 있는 폴더가 모듈이고 domain은 그 폴더 이름이다(지금 저장소에서 모듈 이름과 다른 것은 `Programs/Commandlet`(RocksCommandlet)뿐이고 문구가 없다). 루트는 순서대로 엔진(저장소의 `Core/Source`·`Engine/Source`(`ThirdParty` 제외)·`Programs`, Localization 폴더 `Engine/Content/Localization`), 엔진 플러그인(`Engine/Plugins` 아래 플러그인 — 플러그인 폴더 이름 순(같으면 경로 순), 소스는 그 `Source`), `--project`면 프로젝트(`Source`)와 프로젝트 플러그인(`Plugins` 아래, 이름 순)이다. 모듈 폴더 아래의 `.h`·`.cpp`·`.inl`·`.mm`(Mac 소스)을 이름 순으로 읽고, 안쪽의 다른 모듈 폴더는 그 모듈 몫이다. 이름이 `Tests`(시험 문구는 제품 문구가 아니다)·`Extras`(다른 엔진용 코드)·`ThirdParty`(외부 코드)인 폴더는 어디서든 들어가지 않는다. 이름이 `Tests`·`TestFixtures`로 끝나는 모듈(시험·시험 fixture)은 어디서든, `Programs` 아래 이름이 `Bench`로 끝나는 모듈(측정 프로그램 — `TextBench`는 비용을 재려고 constexpr 배열로 `Loc` 키를 만든다)도 읽지 않고 모듈 수에도 세지 않는다. 데모 프로그램(UiDemo)은 읽는다(데모 문구도 번역 대상이다). 문구가 없는 모듈은 동기화에 넘기지 않는다. 플러그인은 폴더를 내려가며 `<폴더 이름>.rocksplugin`(대소문자 구분 — 런타임 PluginCatalog와 같은 판정)이 있는 첫 폴더다(그 안은 더 찾지 않는다 — 이름이 다른 `.rocksplugin`만 있는 폴더는 플러그인이 아니고 아래를 계속 찾는다). 폴더는 32단계까지만 내려간다(넘으면 폴더 link 순환일 수 있어 오류 — 동기화하지 않는다).
- **C++ lexer**(LZ3h1 — `ScanCodeTexts`). 파일 하나의 byte를 읽어 찾은 문구와 오류를 낸다.
  - 건너뜀: `//`·`/* */` 주석, 문자열·문자 리터럴(이스케이프), raw 문자열(`R"x(...)x"`, 접두 `u8`·`u`·`U`·`L` 포함), 숫자(`1'000`의 `'`), 전처리 줄(`\` 이어짐 포함 — `#include <Localization/Loc.h>`의 `Loc`을 보지 않는다), 코드의 `\`+줄바꿈(`\`로 끝나는 `//` 주석은 다음 줄도 주석), 파일 첫 UTF-8 BOM. 리터럴·주석·raw 문자열이 닫히지 않고 파일이 끝나면 거기서 멈춘다(호출 안이 아니면 오류 아님).
  - 찾기: 식별자 `Loc`·`Invariant` 뒤(주석·공백 건너) `(`. 앞 토큰이 `.`·`->`이거나, `::`인데 그 앞이 `rocks`가 아니면 다른 이름이다. 앞 토큰이 `return`·`co_return`·`co_yield`·`throw`·`case`·`else`·`do`가 아닌 식별자이거나 `>`이면 선언이다(`consteval TextLiteral Loc(...)`, `friend ... Loc(`) — 건너뛴다.
  - `#define` 본문(이어짐 포함)에서 `Loc(`·`Invariant(`를 찾으면 오류다("Loc inside a macro definition"). 매크로 이름(`#define Loc_H`, `#define Loc(k, s)`)은 본문이 아니다.
  - 호출 인자 안의 전처리 줄(`#if` 갈래로 원문 고르기)은 오류다 — lexer가 모든 갈래를 이어붙이게 되므로 호출 밖에서 고르게 한다. 파일이 호출 안에서 끝나면 "the Loc call is not closed"다.
  - 인자: `Loc`은 리터럴 열, `,`, 리터럴 열, 그리고 선택으로 `,` 뒤 `LocInfo` 초기화(`{...}` 또는 `LocInfo{...}`·`rocks::LocInfo{...}`) 안의 지정 초기화 `.note = <리터럴 열>`·`.maxChars = <정수 리터럴>`(빈 `{}` 가능), `)`. `Invariant`은 리터럴 열 하나, `)`. 리터럴 열은 이웃한 보통 문자열 리터럴(`"..."`)과 접두 없는 raw 문자열의 이어붙이기다. 접두 있는 문자열(`u8`·`L`…)·사용자 정의 접미(`"x"_sv`)·식별자·식·다른 꼴은 오류다("argument N of Loc is not a string literal"). 정수 리터럴은 10진·16진·8진·2진, `'` 구분자, `u`·`U` 접미다.
  - 이스케이프: `\'` `\"` `\?` `\\` `\a` `\b` `\f` `\n` `\r` `\t` `\v`, 8진 1–3자리, `\x` 16진(값이 255를 넘으면 오류), `\u`·`\U`(UTF-8로 — 서로게이트·U+10FFFF 초과는 오류).
  - 값 검사(`#if`의 모든 갈래를 읽으므로 이 플랫폼에서 컴파일되지 않은 코드도 본다 — 컴파일 때 검사와 같은 규칙): 키 문법(`IsValidTextKey`), 원문이 비었음·NUL·`MaxTextLiteralBytes` 초과·잘못된 UTF-8·서식 문법(5.2절, `Loc`만), 메모가 NUL·`MaxTextNoteBytes` 초과·잘못된 UTF-8, `maxChars`가 `MaxTextMaxChars` 초과.
  - 오류마다 파일·행·열(1부터, 열은 byte — BOM 뒤부터 센다, 값 오류는 그 인자의 첫 리터럴 자리)과 영어 메시지다. 한 호출의 오류는 하나만 낸다(첫 오류). 오류가 난 호출은 문구 목록에 넣지 않는다.
- **동기화 핵심**(LZ3h2 — `SyncTextFiles`). 입력은 루트 목록(Localization 폴더 경로, domain마다 모은 문구와 쓰인 자리), 오늘 날짜(`YYYY-MM-DD` 달력 날짜 — Retired), 파일 시스템이다. 날짜가 틀리거나 Localization 폴더 경로가 비면 InvalidArgument다. 오류가 하나라도 있으면 어느 루트의 아무 파일도 쓰지 않는다(종료 코드 1).
  - **합치기**: 한 루트 안에서 같은 키는 원문·메모·`maxChars`가 모두 같아야 한다(다르면 모든 자리를 적은 오류 — 같은 원문이 여러 모듈이면 모듈 이름 순 첫 domain, 7.1절). 여러 루트에서 같은 키를 같은 원문·메모·`maxChars`로 쓰면 루트 순으로 처음 쓴 루트만 갖는다(프로젝트가 엔진 키를 같은 선언으로 쓰면 엔진 파일에만 있다 — 언어 파일 사이 같은 키는 실행 중 읽기가 모두 거부하므로). 하나라도 다르면 모든 자리를 적은 오류다(4.3절 — 실행 중 읽기의 루트 합치기도 선언 전체가 같아야 한다). `Invariant`은 파일에 넣지 않는다. 키 문법 위반·빈 원문·원문 서식 오류(5.2절)는 모든 자리를 적은 오류다(lexer를 거치지 않은 입력도 막는다). domain 이름은 파일 이름이므로 ASCII 글자·숫자·`_`·`-`·`.`만, `.`로 시작하지 않아야 하고, `Retired`·`Waivers`(대소문자 무시 — 예약 파일), 같은 루트에서 같거나 대소문자만 다른 두 이름은 오류다.
  - **원문 언어 파일**: domain마다 `en/<domain>.json5`. 첫 줄은 주석 `// Generated by RocksCommandlet text-sync. Do not edit: change the Loc calls in code and run text-sync.`, 그다음 Core `JsonWriter` 기본 형식(들여쓰기 2칸, 따옴표 키, LF)으로 `format`·`culture`·`domain`·`texts`. 항목은 키의 byte 순, 필드 순은 `source`·`note`·`args`·`maxChars`(없는 것은 쓰지 않음). `args`는 원문 서식의 사용에서 정한다(`TextPatternOutline` — Number는 `"number"`, select만 쓰인 인자는 `"text"`, 값 자리뿐인 인자는 적지 않는다 — C++ 호출 자리의 값 형식은 `Format` 호출이 따로라 lexer가 알 수 없다). 문구가 없는 domain의 `en` 파일은 지운다. `en` 폴더 바로 아래 `.json5`만 도구 소유다(`Meta`·`Assets`는 LZ5).
  - **언어 파일 읽기**: Localization 폴더 바로 아래 폴더 가운데 `en`이 아니고 이름이 정규화한 언어 태그인 것(아니면 Warning 뒤 건너뜀 — 실행 중 읽기도 찾지 않는다). 폴더 바로 아래 `.json5`에서 예약 이름 `Retired.json5`·`Waivers.json5`를 뺀 것이 언어 파일이다(대소문자만 다르게 적은 예약 이름은 오류 — 실행 중 읽기는 대소문자 무시로 건너뛴다). 파싱 실패, 머리(format·culture·domain·texts — culture는 실행 중 읽기처럼 정규화해 비교, domain은 파일 이름 그대로) 위반, 같은 키가 여러 파일에 있음(자리마다 한 번), 객체가 아닌 항목, 다시 쓸 수 없는 값(JSON5의 `NaN`·`Infinity`, 너무 깊은 중첩 — 그 자리)은 오류다(아무 파일도 쓰지 않는다 — 고칠 사람이 보도록 손대지 않는다). 항목의 필드는 모두 보존한다(모르는 필드·틀린 값·숫자 표기도 그대로 — 7.4절 검사 몫).
  - **이름 변경 짝**(루트마다 한 번, 언어와 무관): 옛 원문 언어 파일(쓰기 전의 `en`)에 있고 새 문구에 없는 키를 없어진 키, 새 문구에 있고 옛 파일에 없는 키를 새 키라 한다. (domain, 원문)이 같은 없어진 키와 새 키가 각각 하나뿐이면 짝이다.
  - **언어마다 고치기**: (1) 새 문구에 있는 키는 그 키의 지금 domain 파일로 간다(모듈을 옮긴 키도 따라간다). `text`가 있고 `translatedFrom`이 지금 원문과 다르고 `state`가 `needs-review`가 아니면 `needs-review`로 바꾼다. (2) 짝이 있는 없어진 키의 항목은 새 키로 옮기고, `text`가 있으면 `state: needs-review`(번역은 그대로 — 사람이 확인), 없으면 `state: new`. (3) 남은 없어진 키는 `text`가 있으면 Retired로, 없으면 버린다. (4) 항목이 없는 새 키(옛 `en`에 없던 키)는 Retired에서 되살린다 — Retired에 그 원문(`source`)의 항목이 하나뿐이고 이 루트의 새 키 가운데 그 원문이 하나뿐일 때(`state: needs-review`, Retired에서 지움). 아니면 `{ state: "new" }`. (5) 다른 루트가 가진 키의 항목(7.2절 — 언어 팩 플러그인·프로젝트가 엔진 키를 번역)은 그 파일에 그대로 두고 (1)처럼 원문 바뀜만 본다. 그 파일은 이 루트에 그 domain이 없어도 지우지 않는다.
  - **Retired.json5**(언어 폴더마다): `{ format: 1, culture, retired: { "<키>": { source, date, text, translatedFrom, state, accepted, ... } } }` — `source`는 없어질 때의 원문(옛 `en`, 없으면 `translatedFrom`, 둘 다 없으면 빈 문자열 — 되살리기 후보가 아니다), `date`는 옮긴 날(입력 날짜), 나머지는 옮긴 항목의 필드 그대로(언어 항목의 같은 이름 `source`·`date` 필드는 바뀌므로 Warning). 필드 순은 `source`·`date`·`text`·`translatedFrom`·`state`·`accepted` 그다음 이름 순이다(새로 옮긴 항목과 남은 항목이 같다 — 두 번째 실행이 바꾸지 않는다). 같은 키가 다시 없어지면 새 항목으로 바꾼다(날짜도 새로). 항목이 없으면 파일을 지운다. 파싱 실패·머리 위반·`source` 문자열이 없는 항목은 오류다.
  - **쓰기**: 언어 파일도 같은 `JsonWriter` 형식이다(키 byte 순, 항목 필드 순 `text`·`translatedFrom`·`state`·`accepted` 그다음 나머지 이름 순). 주석은 보존하지 않는다 — 바뀐 파일만 다시 쓰므로 바뀌지 않은 파일의 주석은 남는다. 바뀜은 항목으로 본다: 있던 파일의 항목을 같은 규칙으로 쓴 내용이 새 내용과 같으면 그 파일(언어 파일·Retired)은 그대로 둔다(손으로 쓴 형식·주석). `en` 파일은 도구 소유라 byte가 다르면 다시 쓴다. 남지 않는 domain의 파일이 남는 domain과 대소문자만 다르면 지우지 않고 오류다(대소문자를 가리지 않는 파일 시스템에서 새로 쓴 파일을 지우게 되므로 — 파일 이름을 고친 뒤 다시 실행). 번역자에게 줄 설명은 원문의 `note`에 둔다. 빈 언어 파일(항목 0)은 지운다. 쓰기는 `WriteFileAtomically`(임시 파일 → 교체), 지우기는 바꾸기를 다 쓴 뒤에 한다. 교체는 보이지만 디렉터리 동기화를 확인하지 못하면 Warning이다. 결과로 쓴·지운 파일 목록과 언어별 바뀐 항목 수를 돌려준다.
- **명령**(LZ3h3 — `text-sync`, `RunTextSyncCommand`(`LocalizationTools/TextSyncCommandlet.h` — 시험이 프로세스 안에서 부른다), RocksCommandlet이 등록): 위 루트에서 lexer로 모아 `SyncTextFiles`를 부른다.
  - 사용법: `text-sync [--root=<저장소 폴더>] [--project=<프로젝트 폴더>] [--date=YYYY-MM-DD] [--check]`. `--root`가 없으면 엔진 폴더(`FindEngineDirectory`)의 부모, `--date`가 없으면 오늘 UTC 날짜(`DateTime::UtcNow`)다. `--check`는 파일을 쓰지 않고 바꿀 파일만 알린다(바뀔 것이 있으면 종료 1 — 생성 파일이 코드와 맞는지 CI·시험이 확인). 모르는 인자·같은 인자 두 번·빈 값·틀린 날짜·저장소 폴더에 `Engine` 폴더가 없음·없는 `--project` 폴더(잘못 적은 경로를 빈 프로젝트로 넘기지 않는다)는 사용법 오류다. 저장소·프로젝트 경로 끝의 구분자는 뗀다.
  - lexer 오류가 하나라도 있으면 동기화하지 않는다(오류가 난 호출이 빠져 키가 없어진 것처럼 보이므로 — 번역을 Retired로 옮기지 않게).
  - 진단은 표준 오류에 `<경로>:<행>:<열>: error|warning: <메시지>`(행 0이면 `<경로>: error: …`). 경로는 저장소 폴더 기준 상대 경로(`/`)다(프로젝트 루트는 프로젝트 폴더 기준 — 프로젝트가 저장소 안에 있으면 더 긴 기준인 프로젝트 폴더). 경고만 있으면 종료 코드는 0이다.
  - 표준 출력: 바뀐 파일마다 `wrote <경로>`·`removed <경로>`(`--check`면 `would write`·`would remove`), 바뀐 항목이 있는 언어마다 `<Localization 폴더> <언어>: added N, needs-review N, renamed N, retired N, dropped N, revived N`, 끝줄 `text-sync: <모듈 수> modules, <문구 수> texts, <쓴 수> written, <지운 수> removed`.
  - 종료 코드 0 성공·1 오류(문구·번역 파일 진단, `--check`의 바뀜, IO·할당 실패 — `text-sync: failed (<오류 이름>)`, 폴더 목록·소스 읽기 IO 실패면 끝에 ` at <경로>`)·2 사용법. 출력 콜백이 실패하면(또는 `write`가 없으면 InvalidArgument) 종료 코드 대신 그 실패를 돌려준다.
  - `SyncTextFiles`의 `TextSyncMode::Check`가 `--check`다(계획과 비교만 하고 쓰지 않는다 — changes는 쓸·지울 파일).
  - 엔진 `en` 파일(`Engine/Content/Localization/en/*.json5`)을 만들어 커밋한다. 시험이 저장소에서 `--check`를 돌려 바뀜이 없음을 본다.
- **코드 문구 등록부 채우기**(LZ3h4 — 4.9절): 호스트 TextService가 시작할 때 원문 언어 파일들로 `SetCodeTextRegistry`를 부른다(CodeLiteral 읽기가 지금 원문을 찾는다).
  - **원문 읽기**(`ReadSourceTexts(files, roots, memory = nullptr)` — `TextCatalog/CatalogFiles.h`): 모든 루트의 `en/*.json5`를 `ReadCultureCatalog`의 원문 단계와 같은 규칙(같은 파일 검사·진단·파일 기억 — 하위 폴더 `Meta`·`Assets`는 읽지 않는다)으로 읽고 키로 합친다. 결과 `TextSourceReadResult`는 `texts`(`CodeTextSource` — 키 byte 순, 키마다 하나, 필드 검사에서 거부한 원문 항목은 없다. 뷰는 결과의 `storage`를 가리켜 결과를 옮겨도 결과가 사는 동안 유효 — `storage`는 손대지 않는다), 진단·`omittedDiagnostics`·`errorCount`(`TextCatalogReadResult`와 같은 뜻), `sourceFiles`(읽은 원문 파일 수 — 거부한 파일 포함)다. 등록부에 들어갈 수 없는 원문 항목(키 문법 `IsValidTextKey` 위반, 빈 원문, NUL, `MaxTextLiteralBytes` 초과, 잘못된 UTF-8 — `SetCodeTextRegistry`·Loc과 같은 규칙)은 Error 진단 "text '<키>' cannot be a code text: <까닭>" 뒤 뺀다(손으로 고친 프로젝트 `en` 파일의 항목 하나 때문에 등록부 전체가 거부되지 않게, 원인 위치가 로그에 남게). 실패하면 그때까지의 진단은 돌려주지 않는다(`ReadCultureCatalog`와 같다). 오류: 빈 루트 InvalidArgument, 같은 키의 다른 원문·args·`maxChars` AlreadyExists(두 자리를 Error 로그에), 폴더 열거·파일 읽기 IO 오류, 할당 실패. 다른 스레드의 읽기와 동시에 불러도 된다.
  - **서비스**(`TextService::FillCodeTextRegistry()`): `ReadSourceTexts`(서비스의 파일 기억 — 깨진 원문 파일은 이전 내용)로 읽어 진단을 `SetCulture`와 같은 형식으로 로그에 남기고 `SetCodeTextRegistry`로 통째 바꾼다. 원문 파일이 하나도 없으면(루트 없음·`en` 폴더 없음 — 엔진 폴더 없는 Sandbox) Info "No source text files were found; the code text registry stays empty" 뒤 `ClearCodeTextRegistry`로 채우지 않은 상태로 둔다(빈 등록부를 채운 것으로 두면 저장된 CodeLiteral이 모두 "코드에서 지운 문구" Error가 된다 — 4.9절은 원문 데이터를 읽지 않았으면 Warning). en 파일 거부는 `OnFileRejected`로 알리지 않는다(화면 알림은 언어 읽기 몫 — 원문 언어를 고른 동안의 en 파일 거부 toast는 후속). 처음 부른 서비스가 등록부의 **소유자**다(프로세스에 하나 — 다른 서비스가 살아 있는 동안 부르면 AlreadyRegistered, 등록부를 바꾸지 않는다). 소유자는 감시 중 원문 언어 폴더(`en` — 대소문자 무시, 변형 `en-GB`는 아니다) 바로 아래 `.json5`·그 폴더 자체의 변경이나 Overflow·RootRemoved를 보면 `ReloadChangedFiles`에서 언어 재게시 전에 다시 채운다. 파괴될 때 `ClearCodeTextRegistry`로 비우고 소유를 놓는다. 읽기·등록 실패(AlreadyExists·IO·등록부 검사 InvalidArgument)는 Error "The code text registry could not be filled from the source text files ({Error}); saved code texts show their stored source"를 남기고 그 오류를 돌려주며 등록부는 그대로다(처음이면 채운 적 없는 상태 — CodeLiteral의 못 찾음은 Warning). 실패해도 소유는 유지한다(원문 파일을 고치면 다음 변경에서 다시 채운다). 게임 스레드에서 부른다. 이미 읽은 CodeLiteral 값은 그대로이고 다음 읽기부터 새 원문이다. 원문 언어가 아닌 언어를 고르면 같은 원문 파일 진단이 `SetCulture`에서 한 번 더 로그에 남는다.
  - **호스트**(`StartHostTextService`): `HostTextServiceDesc::fillsCodeTextRegistry`(기본 참)면 감시를 연 뒤·처음 언어 고르기 전에 `FillCodeTextRegistry`를 부른다. AlreadyRegistered(호스트 구성 오류 — 소유 서비스 둘)는 Error 뒤 시작 실패이고, 그 밖의 실패는 위 Error만 남기고 시작을 계속한다(언어 고르기와 같은 규칙 — 데이터 문제로 엔진이 뜨지 않으면 고칠 수 없다). 등록부는 게임 문구의 원문이 있어야 하므로 프로젝트 루트를 가진 서비스가 채운다: Strata는 게임 미리보기 서비스(엔진·프로젝트 루트 — 에디터 UI 서비스가 쓰는 키의 상위집합)이고 에디터 UI 서비스(엔진 루트만)는 `fillsCodeTextRegistry = false`다. Sandbox·UiDemo는 하나뿐인 서비스가 채운다(둘 다 지금은 프로젝트 폴더를 받지 않아 엔진 루트만 — Sandbox가 프로젝트를 받게 되면 `projectDir`를 넘긴다). 기본값이 참인 까닭: 채우기를 잊은 호스트는 조용히 Warning만 내지만, 소유 서비스 둘은 시작 실패로 크게 드러난다(서비스를 더 만드는 호스트 — 나중의 한 프로세스 서버·클라이언트 — 는 명시적으로 끈다).
  - 출시 빌드의 원문 언어 catalog(`en.textcat`의 코드 키 → 원문)로 채우기는 이진 catalog 단계(7.6절)다.
- **Sparks**: 동기화 핵심은 모은 문구만 받는다. 스크립트 패키지 찾기(EI6d의 프로젝트 패키지 배치)와 `Compilation::LocTextAt` 연결은 LZ6이다.

### 7.4 text-check

`RocksCommandlet text-check [--cultures ...] [--strict] [--invariants] [--assets]` — CI에서 돈다. 종료 코드는 오류가 있으면 1이다.

| 검사 | 수준 |
|---|---|
| 원문 언어 파일이 코드와 다름(text-sync를 안 돌림) | 오류 |
| 같은 키에 다른 원문·메모·글자 수 한도, 대소문자만 다른 키 | 오류(모든 자리) |
| 키 출처 규칙(플러그인 접두, 프로젝트가 엔진 키를 다른 원문으로 씀 — 4.3절) | 오류 |
| `Loc` 인자가 리터럴이 아님, 매크로가 `Loc`을 감쌈 | 오류 |
| `Text::FromValue`에 문자열 리터럴·파일 안 문자열 상수 | 오류(LP3) |
| 에셋의 CodeLiteral 키가 코드에 없음 | 오류(4.9절) |
| 에셋 문구 원문의 서식 문법 | 오류(5.2절) |
| 낡은 항목인데 확정 전(손으로 고침) | 경고 — `text-accept`로 확정하라는 안내 |
| 서로 다른 에셋에 같은 에셋 문구 id | 오류(6.4절, `text-fix-ids`) |
| 언어 파일의 모든 항목에 7.9절 항목 검사 | 7.9절 표의 수준 |
| 빈 번역, 낡은 번역 | 언어별 개수 보고. `--strict`에서 오류 |
| 다른 키가 같은 원문이고 `CommonText`에 있음 | 경고 |
| 원문이 문장 조각으로 보임(끝이 공백, 인자 없이 문장 부호만) | 경고 |
| `--invariants`: 엔진 저장소의 `Invariant` 사용처 목록 | 보고 |
| `--assets`: 언어별 에셋 판이 빠진 목록 | 보고 |

### 7.5 번역자 형태: 내보내기·가져오기

번역자는 언어 하나를 파일 하나로 받는다. 모듈·에셋·메타데이터로 흩어진 JSON5를 찾아다니지 않는다.

`RocksCommandlet text-export --culture=ko --out=<파일> [--format=po|xliff|csv] [--only=todo]`(인자 규칙은 "LZ3j 구현 규칙")

- **PO**(기본, gettext): UE도 번역자 교환에 쓰는 형식이다(`Config/Localization/PortableObjectExport.ini`, `Developer/Localization/Public/PortableObjectFormatDOM.h`). UE 프로젝트를 해 본 업체와 Poedit·Weblate·Crowdin·Lokalise가 바로 읽는다.
  - 항목마다 `msgctxt`에 키, `msgid`에 원문, `msgstr`에 번역.
  - `#.` 추출 주석에 메모·인자(`arg Count: number`)·글자 수 한도(`MaxChars: 8`), `#:` 참조에 쓰인 자리(코드 `파일:행`, 최대 5개 — 차례와 표기는 "LZ3j 구현 규칙"). 에셋 문구(경로·필드)의 쓰인 자리는 에셋 단계(LZ5)에서 더한다.
  - 낡은 항목은 `#, fuzzy`와 `#| msgid "옛 원문"`(이전 원문)으로 낸다. 번역자 도구가 차이를 보여 준다.
  - gettext 복수형 문법(`msgid_plural`)은 쓰지 않는다. ICU 복수형을 `msgid`·`msgstr` 안에 그대로 둔다(UE와 같다).
- **XLIFF**(전문 번역 도구용): 1.2다(LZ3j 결정 — 도구 지원이 가장 넓다). 글자 수 한도는 `maxwidth`·`size-unit="char"`, 문맥은 `<note from="developer">`, 낡은 항목은 `state="needs-review-translation"`과 `<alt-trans>`의 옛 원문·옛 번역.
- **CSV**(표 계산기용, 작은 팀): 열은 `key, area, source, translation, state, note, args, maxChars, used, previousSource, base`. UTF-8 BOM과 CRLF로 써서 Excel이 바로 연다.
- **인자 자리는 보호하지 않는다.** 번역자는 원문에 없던 구조를 새로 넣어야 할 때가 있다(한국어 `{Name, josa, 을}`, 러시아어에서 원문의 `{Count}`를 plural 블록으로 펼치기). 보호 요소(`<ph>`)로 잠그면 이것을 못 한다. 대신 가져오기의 항목 검사(7.9절)가 인자 이름·문법·범주를 막는다. ICU 모드가 있는 도구(Crowdin·Lokalise)는 그 모드로 읽어도 된다.
- **기준 지문**: 내보낼 때 항목마다 (그때의 원문 revision, 그때의 번역문 해시)를 기록한다. 번역 도구가 주석이나 모르는 속성을 버려도 잃지 않도록, 정본은 저장소의 내보내기 기록 `<루트>/Content/Localization/<언어>/Exports/<내보내기 id>.json5`다(커밋해서 가져오는 사람이 달라도 쓴다). 파일에는 내보내기 id 하나만 넣는다(PO 헤더 `X-Rocks-Export-Id`, XLIFF `<file>` 속성, CSV 첫 행 주석). 대부분의 도구가 헤더를 보존한다. 보조로 항목마다 `#. rocks-base: ...`(PO)·unit 속성(XLIFF)·`base` 열(CSV)도 넣는다. 7.9절 충돌 판정에 쓴다.
- `--only=todo`(또는 상태 이름 목록)로 할 일만 내보낸다. 기본은 그 언어의 전부다.

`RocksCommandlet text-import <파일> --culture=ko [--apply] [--trust-unbased] [--allow-clear]`

- 기본은 미리보기다: 쓸 항목·거부할 항목·충돌 항목을 보고만 하고 파일을 바꾸지 않는다. `--apply`가 있을 때만 쓴다.
- 통과한 번역을 언어별 JSON5의 맞는 파일에 쓰고 `translatedFrom`을 기준 지문의 원문으로, `state`를 `translated`로, `accepted`를 그 번역의 해시로 채운다. 파일의 검토 상태는 쓸지 말지만 정한다(`reviewed`는 저장소에서 검수자가 정한다 — 가져오기가 올리지도 내리지도 않는다).
- **확정하지 않는 항목**: 검토 표지가 "아직"인 항목(PO `#, fuzzy`, XLIFF `state="initial"` 등)은 쓰지 않고 "검토 안 됨"으로 보고한다. 낡은 번역이 그대로 최신으로 바뀌는 일을 막는다(LD4). 내보내기는 낡은·확인 요청·확정 전 번역에 이 표지를 단다.
  - 표지를 담는 형식(PO)에서는 번역자가 표지를 지운 것이 확정이다(옛 번역이 새 원문에도 맞을 때). 번역문이 저장소의 낡은 번역과 같은데 표지가 없으면 쓰되 경고를 낸다(표지를 버리는 도구를 거쳤으면 보인다).
  - 표지가 빠질 수 있는 형식(XLIFF `state` 없음, CSV `state` 빈 칸)에서 번역문이 저장소의 낡은 번역과 같으면(번역자가 손대지 않고 돌려준 경우) "검토 안 됨"이다.
- 항목 검사·거부·충돌 규칙은 7.9절이다.

`RocksCommandlet text-accept --culture ko --key <키>`(또는 `--all-unaccepted`): JSON5를 손으로 고친 뒤 확정한다. 대상은 확정 전 항목(`text` 해시 ≠ `accepted`)과 text-sync가 확인을 요청한 확정 항목(`state: needs-review`)뿐이다. 7.9절 항목 검사를 거쳐 `translatedFrom`을 지금 원문으로, `state`를 `translated`로, `accepted`를 새 해시로 맞춘다. 손대지 않은 낡은 항목은 대상이 아니다.

저장소의 정본은 JSON5다. PO·XLIFF·CSV는 교환용이라 저장소에 두지 않는다.

### 7.6 쿠킹과 이진 catalog

- 프로젝트 설정 `Localization.cultures`(출시 언어 목록, [설정 시스템](../ConfigSystem.ko.md) 표기)와 명령줄 `--cultures`로 넣을 언어를 고른다(UE `CulturesToStage` — CK 412–422행).
- 출시 언어는 쿠킹 전에 `text-check --strict`를 통과해야 한다(7.9절 출시 문).
- **어떤 문구를 넣나**: 쿠킹 대상 타깃(Game·Client·Server)의 링크 폐포에 든 모듈의 코드 문구, 그 프로젝트의 스크립트 문구, 쿠킹하는 에셋의 에셋 문구. 에디터·Developer 모듈 문구와 메타데이터는 넣지 않는다(UE의 Engine·Editor target 구분 — `Config/BaseEditor.ini` 13–17행). 에디터는 `<언어>.editor.textcat`을 따로 만든다.
- 언어마다 이진 catalog 하나: `Localization/<언어>.textcat`.
- 형식(판 1): 머리(표지 `RTXC`, 판, 언어, 항목 수, 내용 해시 BLAKE3) → TextId 정렬 배열(`GuidLess` — (high, low) 부호 없는 수치 순, 엄격 증가라 중복 없음)과 항목마다 (sourceRevision, 번역 오프셋·길이) → UTF-8 번역 묶음 하나. 읽을 때는 `Create`를 거치지 않으므로 엄격 증가·오프셋+길이 범위·UTF-8을 검사하고 어기면 CorruptData다. 빈 번역은 넣지 않는다(원문이 보이는 것이 정상 동작이고 진단은 missing으로 센다).
- 쿠킹은 번역문마다 7.9절 항목 검사를 다시 한다. 오류가 하나라도 있으면 **쿠킹이 실패**한다(항목을 조용히 빼지 않는다).
- 쿠킹 결과는 결정적이다(같은 입력 → 같은 byte).
- **메모리 안 catalog**(LZ3a): 전의 `CatalogSnapshot`은 항목마다 `String`을 따로 만들고, 조회는 전체 선형 탐색이며, 생성 때 중복 검사가 O(n²)이고, 하드 상한이 항목 4096·16 MiB였다. 지금은:
  - snapshot = `GuidLess` 순 TextId 정렬 배열 + 같은 순서의 (sourceRevision, 오프셋, 길이) 배열 + UTF-8 번역 묶음 하나(`LocalizationInternal.h` `CatalogData`). `Create`는 입력 순서를 묻지 않고 색인을 정렬해 채운다. 이진 catalog는 그대로 올리고(복사 한 번, LZ5), JSON5는 읽어서 `Create`로 같은 꼴을 만든다(LZ3c).
  - 조회는 이진 탐색(`TextResolve.cpp` `Translate`), 중복 검사는 정렬 뒤 이웃 비교(`AlreadyExists`).
  - 해석 작업량(`TextResolveLimits::maxWork`)에서 사슬 단계마다 조회는 1이다(빈 catalog 단계는 0).
  - 한도는 이름 있는 상수 `MaxCatalogEntries` 1M, `MaxCatalogBytes` 256 MiB이고 `CatalogLimits` 기본값이다. 이보다 큰 한도는 `InvalidArgument`, 입력이 한도를 넘으면 `CapacityExceeded`다. 오프셋·길이는 `uint32`다(`MaxCatalogBytes`가 4 GiB 아래라는 static_assert).
  - 항목마다의 검사(id·revision 0, byte 한도, 번역 UTF-8)를 모두 마친 뒤 중복을 본다. 번역 UTF-8은 사전 검사와 `String::TryAppend`에서 두 번 검사한다(할당 전에 오류를 정하려고) — 256 MiB 적재가 느리면 검사 없는 내부 append를 더한다.
- 개발 중(쿠킹 전) 에디터·Sandbox는 JSON5를 바로 읽어 catalog를 만든다(7.8절). 출시 빌드는 이진 catalog만 읽는다.

### 7.7 진행 현황

`RocksCommandlet text-status [--culture=ko] [--format=csv]`는 언어별·영역별로 전체·번역·검수·낡음·확정 전·새·거부 항목 수와 단어 수(원문 기준)를 표로 낸다. 번역 발주(분량 산정)와 출시 판단에 쓴다.

**LZ3i 구현 규칙**(`text-check`·`text-accept`·`text-status` — LZ3i1–LZ3i5).

- **검사용 읽기**(LZ3i1 — `InspectCultureFiles(files, roots, culture)` — `TextCatalog/CatalogInspection.h`). 도구가 언어 하나의 번역 상태를 항목마다 본다. `ReadCultureCatalog`와 같은 읽기(같은 reader — 파일 머리·필드 검사·원문 합치기·키 판정·진단)를 하고 catalog 대신 다음을 돌려준다(파일 기억은 쓰지 않는다 — 도구는 디스크 내용 그대로 본다).
  - `files`: 읽은 파일 경로(원문 파일 → 언어 파일, 읽은 순 — 항목의 `file`이 가리킨다. 도구 파일 Retired·Waivers는 읽지 않으므로 없다).
  - `rejectedFiles`: 통째로 거부한 파일(크기·문법·머리)의 `files` 색인(읽은 순). 그 파일의 항목은 결과에 없다. 진단 수 한도와 상관없이 모두 담는다(text-import 판정 6 — LZ3j2).
  - `sources`: 합친 원문 항목(키 byte 순, 키마다 하나 — 필드 검사에서 거부한 것은 없다). 키·원문·처음 정의한 파일·위치.
  - `rejectedSources`: 필드 검사에서 거부한 원문 항목의 키(키 byte 순 — 두 원문 파일에서 거부했으면 두 번 있다). 그 키의 언어 항목이 없거나 다른 까닭으로 거부돼도 원문이 거부됐음을 안다(text-check 안 쓰인 승인 이유).
  - `entries`: 언어 항목(읽은 순). 키·`text`·`translatedFrom`·`state` 값(없으면 빈 값 — `hasText`가 `text` 필드가 있었는지, `Rejected`는 키·자리·원문 색인만)·상태·원문 색인(`sources` — 없으면 `IndexNone`)·파일·항목 위치·`text` 위치·`stale`(`text`가 있고 `translatedFrom`이 지금 원문과 다름)·발견 구간·발견 오류 수.
  - 상태 `TextEntryStatus`: `Rejected`(필드 검사 거부), `NoText`(번역 없음), `Duplicate`(언어 파일 둘 이상), `UnknownKey`(원문에 없음), `SourceRejected`(원문 항목 거부) — `NoText`를 뺀 넷(거부 상태 넷 — `Rejected`·`Duplicate`·`UnknownKey`·`SourceRejected`)은 진단을 `ReadCultureCatalog`와 같게 낸다. `Current`(확정, `translatedFrom` = 지금 원문), `Stale`(확정, 원문이 바뀜), `Unaccepted`(확정 전 — `stale`이면 낡은 원문 위에서 고친 것).
  - `findings`: 항목 검사(7.9절 `TranslatedTextChecker`) 발견 — 항목 색인·종류·수준·영어 메시지(`text '<키>' …`). `Current`와 `Unaccepted` 항목을 지금 원문으로 검사한다(미리보기가 보이는 것, `text-accept`가 확정할 것). `Stale`은 검사하지 않는다(원문이 보이므로 — 낡음은 개수로 보고). 발견은 진단에 넣지 않는다(부르는 쪽이 승인과 대조해 낸다). 오류 발견이 있어도 상태는 그대로이고 항목의 발견 오류 수가 0이 아니다(`ReadCultureCatalog`는 그 항목을 거부한다). 확정 전 Warning 진단은 내지 않는다(상태로 안다).
  - 진단·`omittedDiagnostics`·`errorCount`는 `ReadCultureCatalog`와 같은 뜻(발견 제외)이고 `findingErrors`는 Error 발견 수다. 키·문자열은 결과의 `storage`를 가리킨다(결과를 옮겨도 유효).
  - 오류: 빈 언어 태그·원문 언어 폴더·빈 루트 InvalidArgument, 원문 파일 둘의 다른 원문 AlreadyExists, IO·할당 실패. 항목 수 한도(`MaxCatalogEntries`)는 catalog를 만들지 않으므로 보지 않는다(파일마다 `MaxTextCatalogFileBytes`가 묶는다).
  - `TranslatedTextIssueName(issue)`는 발견 종류의 이름(`invalid-utf8`·`empty-text`·`invisible-character`·`pattern-syntax`·`unknown-argument`·`missing-argument`·`argument-kind`·`unknown-selector`·`fullwidth-braces`·`josa-outside-korean`·`rich-text-tags`·`whitespace`·`untranslated-copy`·`too-long`)이다. Waivers와 출력이 쓴다. `TryParseTranslatedTextIssue`가 이름을 종류로 되돌리고(대소문자 구분), `TranslatedTextIssueSeverity`가 종류의 수준(종류마다 고정 — `missing-argument`·`josa-outside-korean`·`whitespace`·`untranslated-copy`만 Warning)을 준다. 검사기도 발견의 수준을 이 표에서 정한다(Waivers가 보는 수준과 한 곳). 열거 밖 값은 계약 위반이라 Fatal이다.
- **도구 명령 공통**(LZ3i2): text-sync의 인자 `--root`·`--project`(같은 규칙 — 사용법 오류도 같다), 루트와 모듈 찾기(7.3절), lexer 모으기, 진단 줄 형식(`<경로>:<행>:<열>: error|warning: <메시지>`, 저장소·프로젝트 기준 상대 경로), IO 실패 줄(`<명령>: failed (<오류>)[ at <경로>]`)을 `text-*` 명령이 함께 쓴다(LocalizationTools 안 공용 부분 — 명령마다 따로 구현하지 않는다). 언어 폴더 목록은 모든 루트의 Localization 폴더 바로 아래 이름이 정규화한 언어 태그이고 `en`이 아닌 폴더의 합집합(태그 순)이다.
- **text-check**(LZ3i2 — `RunTextCheckCommand`, `LocalizationTools/TextCheckCommandlet.h`).
  - 사용법 `text-check [--root=] [--project=] [--cultures=<태그>,<태그>…] [--strict] [--invariants]`. `--cultures`의 태그는 `CultureTag`로 정규화한다. 태그가 틀리거나 `en`이거나 같은 태그가 두 번이면 사용법 오류다. 없으면 언어 폴더 목록 전부다. 폴더가 어디에도 없는 언어도 검사한다(모든 문구가 new다 — 출시 언어를 잘못 적었을 때 드러난다). `--assets`는 에셋 문구(LZ5)와 함께 더한다(지금은 모르는 인자).
  - (1) 코드 문구를 모은다(text-sync와 같다). lexer 오류는 오류다.
  - (2) lexer 오류가 없으면 `SyncTextFiles`를 Check로 불러 진단을 그대로 내고, 바꿀 파일(원문 언어 파일·언어 파일·Retired)마다 오류 "the file does not match the code; run text-sync"를 낸다. 같은 키 다른 원문·메모·글자 수 한도와 프로젝트가 엔진 키를 다른 원문으로 쓴 것(4.3절)은 이 동기화 진단이고, 도구 소유 필드를 손으로 고친 것(7.9절 마지막 행)도 여기서 걸린다. lexer 오류가 있으면 비교하지 않는다(오류 난 호출이 빠져 키가 없어진 것처럼 보이므로) — 표준 오류에 그 사실을 한 줄 알린다.
  - (3) 코드 문구 검사(모든 루트의 `Loc`): ASCII 소문자로 같고 byte로 다른 키 — 쓰인 자리마다 오류("differs from '<다른 키>' only in letter case"). 플러그인 루트의 키 첫 segment가 플러그인 이름(플러그인 폴더 이름)과 다름 — 자리마다 오류. `Common.`으로 시작하지 않는 키의 원문이 엔진 루트 `Common.` 키의 원문과 byte로 같음 — 키마다 첫 자리에 경고("…; use CommonText"). 문장 조각 — 원문 끝이 공백 글자(공백·탭·CR·줄바꿈·NBSP·NNBSP·U+3000)이거나, 인자가 없고 서식 밖 글자에 문자·숫자(L*·N*)가 없음 — 키마다 첫 자리에 경고. 서식 밖 글자는 태그를 벗긴 뒤 서식 파서(5.2절)가 검사 모드 글자 hook(`OnCheckedLiteral`)으로 내는 글자 구간이다: 문구와 모든 선택 인자 case 본문의 글자이고 따옴표 인용(`'{'`·`''`)은 푼 글자다(text-status 단어 수도 같은 글자 — 서식 자리는 단어를 나누고 인용 따옴표는 나누지 않는다). 플러그인 이름이 키 segment 문법(`[A-Za-z0-9_]+`) 밖이면 키로 맞출 수 없으므로 자리마다가 아니라 플러그인마다 첫 자리에 오류 한 줄("rename the plugin folder")이다.
  - (4) 언어마다 `InspectCultureFiles`(모든 루트): 진단을 내고, 발견을 낸다(승인한 경고는 내지 않는다 — LZ3i3). 원문 언어 파일은 언어마다 다시 읽으므로 앞 언어에서 낸 것과 같은 진단(수준·파일·행·열·메시지)은 다시 내지도 세지도 않는다. 진단 상한(`MaxTextCatalogDiagnostics`)을 넘어 목록에 없는 진단은 "N more translation file diagnostics are not shown" 한 줄을 내고 오류·경고 수에 모두 센다. `--cultures`가 없을 때 이름이 정규화한 언어 태그가 아닌 언어 폴더는 검사하지 않는다 — (2)의 동기화 진단이 경고하고, (2)를 건너뛰었으면 text-check가 같은 경고("it is not checked (and not read at run time)")를 낸다. `Unaccepted`이고 `stale`인 항목에 경고 "text '<키>' was edited on an old source and is not accepted; check it against the new source and run text-accept". 원문 파일 둘의 다른 원문(AlreadyExists — 원문 파일은 언어와 무관하다)이면 오류 한 줄 "the source language files could not be merged; see the errors above"을 내고 나머지 언어도 읽지 않는다(같은 충돌을 언어마다 되풀이하지 않게 — 원인은 (2)의 동기화 진단과 Error 로그). (2)를 건너뛰었으면 위에 원인이 없으므로 끝을 "fix the code text errors above and run text-check again to see the conflicting texts"로 바꾼다.
  - 언어마다 개수 줄 `text-check <언어>: <원문 수> texts, current N, stale N, new N, unaccepted N, rejected N, waived N`. new는 번역이 있는 항목(`Current`·`Stale`·`Unaccepted`)이 없는 원문 수, rejected는 거부 상태 넷(`Rejected`·`Duplicate`·`UnknownKey`·`SourceRejected`)인 항목과 발견 오류가 있는 항목의 수(중복은 키마다 하나 — `Duplicate` 항목이 하나라도 있는 키는 그 키의 항목(필드 거부 `Rejected` 포함)을 모두 합쳐 하나, 원문에 없는 키도 센다)다. current·unaccepted는 발견 오류가 없는 것만 센다.
  - (5) `--invariants`면 표준 출력에 `Invariant` 자리마다 `<경로>:<행>:<열>: invariant "<원문>"`(lexer 순)을 낸다. 원문은 C 문자열 이스케이프(`\"`·`\\`·`\n`·`\t`·`\r`, 그 밖의 제어 문자와 DEL은 `\xNN`)로 적어 한 자리가 한 줄이다.
  - 끝줄 `text-check: <오류 수> errors, <경고 수> warnings`(표준 오류 — 오류가 있으면 종료 1). 종료 0 성공·1 오류·IO 실패·2 사용법.
  - LP3(`FromValue`)는 정책 검사(3.5절 LZ2d6)가 CI에서 하므로 text-check는 다시 하지 않는다(한 구현). 7.4절 표의 에셋 행(CodeLiteral 키·에셋 원문 서식·에셋 id 중복)과 `--assets`는 LZ5다.
- **`--strict`와 Waivers**(LZ3i3 — 출시 문, 7.9절).
  - `--strict`면 언어마다 new가 있으면 오류 한 줄("N texts have no <언어> translation"), `Stale`이 있으면 오류 한 줄("N <언어> translations are stale"), `Unaccepted` 항목마다 오류, `Current`이면서 `state: needs-review`인 항목마다 오류("text '<키>' needs review (state: needs-review); check it and run text-accept" — text-sync가 이름 바꿈·되살림에 붙인 확인 요청, 7.9절 출시 문의 "needs-review 0"), 승인하지 않은 Warning 발견마다 오류(같은 메시지 뒤 승인 예시 `waive it in <언어>/Waivers.json5: "<키>": { "<종류>": { sourceRevision: "<16 hex>", translation: "<8 hex>", reason: "..." } }`)다. 코드 문구 경고((3)의 CommonText·문장 조각)와 Waivers 경고는 언어 몫이 아니라 경고로 남는다. 두 줄은 `text-check <언어>: error: …` 꼴이고 개수 줄 뒤다. 낡지 않은 `Unaccepted`의 메시지는 "text '<키>' is not accepted; check it and run text-accept"(낡은 것은 (4)의 경고 문장을 오류로)다. 발견은 원문이 있는 항목(`Current`·`Unaccepted`)에만 있으므로 원문 없는 발견은 계약 위반(Fatal)이다.
  - 읽기는 `LocalizationTools/Private/TextWaivers.h`(`ReadTextWaivers` — 모듈 안, 실행 중 읽기는 Waivers를 건너뛴다)다. 결과는 (키 byte, 종류) 순이고 쓸 수 있는 승인만 담으며 진단은 모두 Error다(상한 `MaxTextCatalogDiagnostics`, 넘친 수는 "N more waiver diagnostics are not shown" 한 줄과 오류 수에 센다). 파일 읽기 IO 실패는 그 경로와 함께 실패다. text-check는 언어마다 그 언어 폴더(모든 루트)의 Waivers를 읽고, 발견마다 (키, 종류) 승인과 지금 원문 revision·지금 번역문 해시를 맞춘다. 출력 순서는 언어 파일 진단 → 발견·확정 전 항목 → Waivers 진단 → 안 쓰인 승인 → 개수 줄이다.
  - `Waivers.json5`(언어 폴더마다, 루트마다 — 그 루트의 언어 파일과 같은 자리): `{ format: 1, culture: "<태그>", waivers: { "<키>": { "<발견 종류>": { sourceRevision: "<16 hex>", translation: "<8 hex>", reason: "<이유>" } } } }`. `sourceRevision`은 승인할 때 원문의 `CodeTextSourceRevision`(소문자 16진수 16자), `translation`은 그때 번역문의 `TextAcceptanceHash`(소문자 16진수 8자 — `accepted`와 같은 값)다. 승인은 (키, 종류)의 Warning 발견을 끈다 — 지금 원문의 revision과 지금 번역문의 해시가 모두 같을 때만(원문이나 번역문이 바뀌면 풀린다 — 번역자가 고치다 같은 종류의 다른 문제를 만들어도 가려지지 않게). `--strict`가 아니어도 승인한 경고는 내지 않는다. waived는 승인으로 경고가 하나라도 꺼진 언어 항목 수다(개수 줄의 다른 칸처럼 문구 단위).
  - Waivers 파일 오류(파싱, 머리 — format 1·culture 정규화해 폴더와 같음·`waivers` 객체·다른 최상위 필드 없음, 객체가 아닌 키·종류 항목, 빈 종류 객체, 모르는 종류 이름, Error 종류(거부는 승인할 수 없다), 다른 필드, 없는 필드, `sourceRevision`이 소문자 16진수 16자가 아님, `translation`이 소문자 16진수 8자가 아님, `reason`이 문자열이 아니거나 공백뿐)는 오류이고 그 항목을 쓰지 않는다(파싱·머리 오류는 파일 전체). 같은 (키, 종류)가 두 자리(두 루트의 Waivers — 한 파일 안의 같은 키는 JSON5 읽기가 거부한다)에 있으면 자리마다 오류이고 어느 것도 쓰지 않는다(키·종류를 읽은 항목이면 다른 오류가 있는 사본도 자리로 센다 — 어느 것이 맞는지 사람이 정한다).
  - 안 쓰인 승인은 경고 "the waiver for '<키>' <종류> no longer applies (…)"다 — 지울지 사람이 정한다(text-sync는 Waivers를 건드리지 않는다). 괄호 안은 위에서부터 처음 맞는 것이다: 원문 항목이 필드 검사에서 거부됨(`rejectedSources`) "the source entry was rejected", 원문에 없는 키 "the key is not in the source language files", revision이 다름 "the source text has changed since it was waived", 그 키에 검사한 항목(`Current`·`Unaccepted`)이 없음 "the translation was not checked (<상태>)"(상태는 그 키 언어 항목의 `no translation`·`stale`·`rejected`·`duplicate` — 고치면 다시 쓰일 수 있다. 언어 파일이 머리에서 거부되면 항목이 없으므로 `no translation`이고 원인은 그 파일 진단이다), 해시가 다름 "the translation has changed since it was waived", 그 밖 "the translation no longer has this warning". 언어를 합칠 수 없어 검사하지 못한 언어는 Waivers도 보지 않는다.
- **text-accept**(LZ3i4 — `RunTextAcceptCommand`, `LocalizationTools/TextAcceptCommandlet.h`).
  - 사용법 `text-accept --culture=<태그> (--key=<키> | --all-unaccepted) [--root=] [--project=]`. 언어는 필수(정규화, `en` 사용법 오류), `--key`와 `--all-unaccepted` 중 정확히 하나, 같은 인자 두 번·`--key`가 키 문법 밖이면 사용법 오류.
  - 루트는 text-sync와 같은 순서로 찾되 코드는 읽지 않는다(`CollectRoots`). 루트를 찾다 폴더가 너무 깊으면(오류 줄) 플러그인 루트가 빠졌을 수 있으므로 아무것도 확정하지 않는다(그 수를 거절로 센다). `InspectCultureFiles`(모든 루트)로 읽고 진단을 낸다(상한을 넘은 진단은 text-check와 같은 한 줄 — "N more translation file diagnostics are not shown"). Waivers는 보지 않는다(승인한 경고도 낸다 — 확정을 막지 않으므로). 원문 파일을 합칠 수 없으면(AlreadyExists) 오류 "the source language files could not be merged; run text-check to see the conflicting texts"이고 아무것도 확정하지 않는다(거절 1로 센다).
  - 대상은 `Unaccepted` 항목과 `Current`이면서 `state: needs-review`인 항목(확인 요청을 푼다)이다. `--key`면 그 키의 대상 항목이고, 없으면 오류(거절 1)이며 까닭은 위에서부터 처음 맞는 것이다: 언어 항목도 원문도 없음 "text '<키>' is not in the source language files", 언어 항목이 없거나 번역이 없음(`NoText`) "text '<키>' has no <언어> translation", 그 밖의 확정 항목(`Current`) "text '<키>' is already accepted", `Stale`(손대지 않은 낡은 번역) "text '<키>' is stale and was not edited; translate it again against the new source", 거부 상태 넷 "text '<키>' cannot be accepted (<rejected·duplicate·unknown key·source rejected>); see the errors above". `--all-unaccepted`면 대상 항목 모두이고, 없으면 표준 출력에 "text-accept <언어>: nothing to accept"(성공).
  - 대상마다 발견을 낸다(text-check와 같은 줄 — Warning은 경고, Error는 오류). 발견 오류가 있으면 확정하지 않는다(오류 "text '<키>' is not accepted because of the errors above" — 7.9절 문은 하나의 검사). 경고는 확정을 막지 않는다(승인은 Waivers 몫).
  - 확정: 대상이 있는 언어 파일마다 다시 읽고(JSON5), 머리가 검사 때와 같은 규칙(최상위 필드가 `format`·`culture`·`domain`·`texts` 넷, `format` 정수 1, `culture`가 정규화해 그 언어, `domain`이 파일 이름과 같음)을 지키고 대상 항목의 `text`가 검사한 것과 같아야 한다(어긋나거나 항목·파일을 읽을 수 없으면 그 항목은 오류 "text '<키>' changed after it was checked; run text-accept again"). 남은 대상의 `translatedFrom`을 지금 원문, `state`를 `translated`, `accepted`를 `TextAcceptanceHash(text)`로 바꾼다(다른 필드와 다른 항목의 값은 그대로). 파일은 text-sync의 언어 파일 쓰기(`LocalizationTools/Private/TextFileWriting.h` — 머리 `format`·`culture`·`domain`·`texts`, 항목 키 byte 순, 필드 `text`·`translatedFrom`·`state`·`accepted` 다음 나머지 이름 순, 객체가 아닌 항목은 그대로 — text-sync와 공용)로 만들어 `WriteFileAtomically` 한다(확정한 파일을 text-sync가 다시 바꾸지 않는다. 주석은 text-sync처럼 남지 않는다). 머리의 `culture`는 정규화한 태그, `domain`은 다시 읽은 값이다. 쓸 수 없는 값(NaN·Infinity·너무 깊은 중첩 — 대상이 아닌 항목에 있을 수 있다)이 있으면 그 파일은 쓰지 않고 파일 오류 "the file has a value text-accept cannot write back (NaN, Infinity or nesting that is too deep); fix it by hand"와 대상마다 오류 "text '<키>' is not accepted because its file cannot be written back"을 내며 다음 파일로 간다. 대상 항목은 원문이 있다(`Unaccepted`·`Current`) — 없으면 계약 위반(Fatal). 파일마다 한 번 쓴다.
  - 파일 시스템: `RunTextAcceptCommand`의 context가 있으면 그것(`platform::FileSystem*`)으로 읽고 쓴다(시험이 "검사 뒤 바뀐 번역문"을 결정적으로 만든다 — 등록은 nullptr로 물리 파일 시스템).
  - 출력: 확정한 항목마다 표준 출력에 `accepted <키> (<경로>)`(파일 순, 파일 안은 키 byte 순), 끝줄 표준 오류에 `text-accept: N accepted, M refused`. 종료 0(거절 0)·1(거절이 있거나 IO 실패)·2(사용법). 확정과 상관없는 파일 진단은 종료 코드를 바꾸지 않는다(text-check 몫).
- **text-status**(LZ3i5 — `RunTextStatusCommand`, `LocalizationTools/TextStatusCommandlet.h`).
  - 사용법 `text-status [--root=] [--project=] [--culture=<태그>] [--format=table|csv]`. `--culture`는 정규화하고 틀리거나 `en`이면 사용법 오류, 없으면 언어 폴더 목록 전부다(이름이 정규화한 언어 태그가 아닌 폴더는 경고 "the folder name is not a normalized culture tag; it is not counted (and not read at run time)"). 폴더가 어디에도 없는 언어도 센다(모두 new). `--format`은 `table`(기본)·`csv`이고 다른 값은 사용법 오류다. 같은 인자 두 번·빈 값·모르는 인자도 사용법 오류다.
  - 루트는 text-accept처럼 코드 없이 찾는다(`CollectRoots`). 루트를 찾다 폴더가 너무 깊으면(오류 줄) 플러그인 루트가 빠졌을 수 있으므로 표를 내지 않고 종료 1이다(틀린 수를 내지 않는다). 언어마다 `InspectCultureFiles`(모든 루트)로 읽고 진단을 표준 오류에 낸다 — 원문 언어 파일 진단은 언어마다 같으므로 앞 언어에서 낸 것은 다시 내지 않는다(text-check와 같은 공용 처리 — `TextToolCommand::FirstDiagnostic`), 상한을 넘은 것은 "text-status <언어>: N more translation file diagnostics are not shown" 한 줄. 발견은 내지 않는다(개수로 보고 — 내용은 text-check 몫). 원문 파일을 합칠 수 없으면(AlreadyExists — 언어와 무관하다) 오류 "text-status: error: the source language files could not be merged; run text-check to see the conflicting texts"를 내고 표를 내지 않고 종료 1이다.
  - 원문(`sources`)마다 그 키의 언어 항목(원문 색인이 그 원문인 것)으로 하나로 분류한다(위에서부터 처음 맞는 것): `Rejected`·`Duplicate`인 항목이나 발견 오류가 있는 항목이 있음 → rejected, 번역이 있는 항목(`Current`·`Stale`·`Unaccepted`)이 없음 → new, `Unaccepted` → unaccepted, `Stale` → stale, `Current`이고 `state: reviewed` → reviewed, 그 밖의 `Current`(`needs-review` 포함) → translated. 여섯이 전체를 나눈다. 원문을 찾지 못한 언어 항목(`UnknownKey`·`SourceRejected` — 원문 색인이 없다. 원문이 있는 항목에 오면 계약 위반이라 Fatal)과, 필드 검사에서 거부돼 합친 원문(`sources`)에 없는 원문은 세지 않는다(text-check 몫 — 다른 원문 파일에 같은 키의 유효한 원문이 있으면 그것으로 센다).
  - 영역은 키의 첫 segment(첫 `.` 앞 — 없으면 키 전체)다. 단어 수는 원문의 서식 밖 글자(text-check 문장 조각과 같은 글자 — `CollectSourceLiterals`: 태그를 벗기고 서식 파서 검사 모드가 내는 글자 구간, 복수·선택 case 본문의 글자도 들고 `#`·인자 이름·키워드는 없다, 서식 자리는 단어를 나누고 인용 따옴표는 나누지 않는다)에서 문자·숫자·결합 표지(L*·N*·M*)가 이어진 덩어리 수다(`'`·`’`가 그런 글자 사이에 있으면 이어 붙인다 — `CountSourceWords`). 태그를 벗긴 원문의 서식이 깨지면(원문 읽기는 태그째 검사하므로 드물다) 그 원문은 0 단어로 세고 경고 "the words of text '<키>' cannot be counted: its source text pattern does not parse without the rich text tags"를 원문 자리에 낸다(언어마다가 아니라 한 번). 단어 수는 원문이 언어와 무관하므로 첫 언어에서 한 번 센다. `words`는 전체, `todo`는 translated·reviewed가 아닌 원문의 단어 수(발주량)다.
  - 표(표준 출력): 언어마다 `text-status <언어>` 줄, 머리 줄, 영역 줄(영역 byte 순), 합계 줄(영역 이름 `(total)` — 괄호는 키 문법 밖이라 영역 이름과 겹치지 않는다)이고 언어 사이에 빈 줄 하나다. 열은 `area total translated reviewed stale unaccepted new rejected words todo`, 사이는 공백 둘, `area`는 왼쪽 정렬(그 언어 표의 머리 `area`·영역 이름·`(total)` 가운데 가장 긴 폭), 수는 오른쪽 정렬(머리와 값 가운데 가장 긴 폭)이고 줄 끝 공백은 없다. 원문이 없으면 합계 줄만(모두 0)이다. 언어가 하나도 없으면(폴더 없음·`--culture` 없음) 표준 출력에 "text-status: no cultures to report" 한 줄이다.
  - CSV(표준 출력): 머리 `culture,area,total,translated,reviewed,stale,unaccepted,new,rejected,words,todo` 한 번(첫 언어를 읽은 뒤 — 원문 합치기 실패면 표준 출력은 비어 있다), 언어마다 영역 줄과 합계 줄(`(total)`), LF, BOM 없음(언어 태그·영역은 따옴표가 필요 없는 글자다). 언어가 없으면 머리만이다.
  - 진단은 종료 코드를 바꾸지 않는다(현황 보고). 종료 0·1(루트 깊이 초과·원문 합치기 실패·IO·할당)·2(사용법). 둘째 언어부터 IO·할당 실패면 앞 언어의 표·CSV 줄은 이미 나가 있다(종료 1이 그 출력을 믿지 말라는 뜻이다).

**LZ3j 구현 규칙**(`text-export`·`text-import` — LZ3j1–LZ3j5, 7.5·7.9절).

- **결정**(12장):
  - XLIFF는 1.2다. Trados·memoQ·Phrase·Crowdin·Lokalise·Weblate가 모두 읽고 쓴다. 2.0은 도구마다 지원이 고르지 않다. 1.2의 대응은 이렇다:
    - 글자 수 한도 → `<trans-unit maxwidth="N" size-unit="char">`
    - 문맥 → `<note from="developer">`
    - 낡음 → `state="needs-review-translation"`과 `<alt-trans>`의 옛 원문·옛 번역
  - `.xlsx`는 만들지 않는다. CSV(BOM·CRLF)를 Excel이 바로 열고, xlsx는 zip·XML 쓰기와 셀 서식 문제만 더한다.
  - `--group`은 없앤다. 항목은 키 byte 순이라 영역별로 모이고, 모듈은 참조(`#:` 파일 경로)로 보인다.
- **내보내기 상태**: 원문마다 하나를 고른다(text-status 분류에서 translated를 `needs-review`와 나눈 일곱).
  - `translated`·`reviewed`·`needs-review`(`Current`이고 `state: needs-review`)·`stale`·`unaccepted`·`new`·`rejected`.
  - `--only=<상태>,…`가 이 이름을 받는다. `todo`는 `translated`·`reviewed`를 뺀 다섯이다.
  - 기본은 전부다. 모르는 이름·빈 목록·빈 이름(`new,`)·같은 상태 두 번은 사용법 오류다. 겹치는 이름(`todo,new` — `new`가 `todo`에 든다)도 같은 상태 두 번이다.
- **내보내기 기록**(LZ3j1). `<기록 루트>/Content/Localization/<언어>/Exports/<id>.json5`.
  - 기록 루트는 그 언어 폴더가 있는 루트 가운데 첫째다. 차례는 프로젝트(`--project`가 있을 때) → 엔진 → 나머지 루트(루트 순)다.
  - 어느 루트에도 언어 폴더가 없으면 오류 줄 `text-export: error: no root has the culture folder <태그>; …`를 내고 종료 1이다. 내보내기는 언어를 더하지 않는다(폴더가 생기면 실행 중 언어 목록·text-sync가 그 언어를 쓰기 시작한다). `Exports` 폴더만 없으면 만든다.
  - 형식: `{ format: 1, culture: "<태그>", id: "<id>", date: "<YYYY-MM-DD>", texts: { "<키>": { sourceRevision: "<16 hex>", translation: "<8 hex 또는 빈 값>" } } }`.
    - `translation`은 내보낼 때 저장소 번역문의 `TextAcceptanceHash`다. 번역문이 없으면(`new`, 필드 거부) 빈 값이다.
    - 키는 byte 순이고, 내보낸 항목만 담는다.
  - `id`는 `<YYYYMMDD>-<8 hex>`다. 8 hex는 id 줄을 뺀 기록 내용(format·culture·date·texts를 쓴 byte)의 `TextAcceptanceHash`다. 같은 날 같은 내용이면 같은 id·같은 파일이 된다(다시 써도 byte가 같다).
  - 같은 이름의 기록이 이미 있고 byte가 다르면(해시 충돌) 덮어쓰지 않는다. 오류 줄 `text-export: error: the export record <경로> already exists with other content (id collision); nothing was exported`를 내고 종료 1이다(아무것도 쓰지 않는다).
  - 실행 중 읽기·text-sync·검사용 읽기는 언어 폴더 바로 아래 `.json5`만 읽으므로 `Exports` 폴더를 보지 않는다(시험으로 확인).
  - 커밋하는 파일이다. 가져오는 사람이 달라도 같은 기준을 쓴다.
- **text-export**(LZ3j1 — `RunTextExportCommand`, `LocalizationTools/TextExportCommandlet.h`).
  - 사용법: `text-export --culture=<태그> --out=<파일> [--format=po|xliff|csv] [--only=<상태>,…] [--date=YYYY-MM-DD] [--root=] [--project=]`.
    - `--culture`·`--out`은 필수다. `--culture`는 정규화하고, 틀리거나 `en`이면 사용법 오류다.
    - `--format` 기본은 `po`다. `csv`는 LZ3j3a부터다. `xliff`는 LZ3j4가 될 때까지 "--format xliff is not supported yet" 사용법 오류다.
    - `--date`는 text-sync와 같은 검사다(없으면 오늘).
  - 읽기:
    - 코드 문구를 모은다(`Collect` — text-check와 같다). 쓰인 자리는 코드에서 얻는다(메모는 `args`·`maxChars`처럼 원문 언어 파일에서).
    - lexer 오류·루트 깊이 초과가 있으면 내보내지 않는다(종료 1 — 쓰인 자리·메모가 빠진 파일을 주지 않는다).
    - `InspectCultureFiles`(모든 루트)로 원문과 언어 항목을 읽고 진단을 낸다. 진단은 종료 코드를 바꾸지 않는다(text-check 몫).
    - 원문 합치기 실패는 text-status와 같은 오류 줄을 내고 종료 1이다.
    - 원문의 `note`·`args`·`maxChars`는 검사용 읽기 결과(`TextSourceInspection` — LZ3j1에서 `maxChars`·`args`·`note`를 더한다)에서 얻는다. 원문 언어 파일이 정본이다. 같은 키를 원문 파일 여럿이 정의하면(원문·`args`·`maxChars`가 같아 합친 것) 메모는 첫 정의(루트 순)의 것이다. 메모는 합치기 조건이 아니다(번역 결과를 바꾸지 않는다).
  - 항목: 원문마다 하나, 키 byte 순이다. 내보내기 상태가 `--only`에 든 것만 넣는다. 넣을 항목이 없어도 파일과 기록을 쓴다(빈 내보내기도 id가 있다).
  - 쓰기: 기록을 쓴 뒤 `--out` 파일을 쓴다(둘 다 `WriteFileAtomically`). `--out`은 명령을 부른 폴더 기준이다(절대 경로면 그대로, `\`는 `/`로 읽는다).
    - `--out`의 폴더는 있어야 한다. 없으면 읽기 전에 오류 줄 `text-export: error: the folder of --out does not exist: <폴더>`를 내고 종료 1이다(기록도 쓰지 않는다).
    - 기록을 쓴 뒤 `--out` 쓰기가 IO로 실패하면 기록은 남는다(같은 날 다시 내보내면 같은 id라 그대로 쓰인다).
  - 출력: 표준 출력에 `text-export <언어>: <N> texts to <out> (export <id>)`. 종료 0·1(위 실패·IO)·2(사용법).
- **PO 쓰기**(LZ3j1).
  - 파일: UTF-8(BOM 없음)·LF.
  - 머리 항목(`msgid ""`·`msgstr` 여러 줄): `Project-Id-Version: Rocks`, `Language: <태그의 - 를 _ 로>`(gettext 꼴 — `pt_BR`), `MIME-Version: 1.0`, `Content-Type: text/plain; charset=UTF-8`, `Content-Transfer-Encoding: 8bit`, `X-Generator: Rocks text-export`, `X-Rocks-Export-Id: <id>`.
  - 항목마다 차례대로:
    1. `#. ` 메모 줄들(메모의 줄마다 — 빈 줄은 `#.`).
    2. 인자마다 `#. arg <이름>: <number|text>`(원문 `args` 선언 순).
    3. `#. MaxChars: <N>`(한도가 있을 때).
    4. `#. rocks-state: <내보내기 상태>`.
    5. 발견마다 `#. <error|warning>: <메시지>`(검사용 읽기의 발견 — 메시지의 줄마다).
    6. `#. rocks-base: <16 hex> <8 hex 또는 ->`(보조 지문).
    7. `#: <경로>:<행>` 쓰인 자리. 저장소·프로젝트 기준 상대 경로이고 경로·행 순으로 최대 5개, 같은 자리는 한 번이다. 경로에 공백 문자(공백·탭·줄바꿈 등)가 있으면 gettext가 나누므로 `#: ` 대신 `#. used: <경로>:<행>`로 쓴다.
    8. `#, fuzzy`: 상태가 `needs-review`·`stale`·`unaccepted`·`rejected`이고 번역문이 있을 때.
    9. `#| msgid "<translatedFrom>"`: 번역문의 `translatedFrom`이 비어 있지 않고 지금 원문과 다를 때(낡은 번역·낡은 원문 위에서 고친 것). 여러 줄이면 이어지는 줄도 `#| "…"`다.
    10. `msgctxt "<키>"`, `msgid "<원문>"`, `msgstr "<번역문 — 없으면 빈 값>"`.
  - 기계 판독 라벨(`rocks-state`·`rocks-base`)은 `rocks-`를 붙여 메모 줄과 나눈다. 인자 줄은 `arg `로 시작한다(인자 이름은 대문자로 시작하므로 소문자 라벨과도 겹치지 않는다). 라벨은 `TextPoFormat.h`의 상수이고 text-import가 같은 상수를 읽는다.
  - 문자열 이스케이프: `\\`·`\"`·`\n`·`\t`·`\r`이고, 그 밖의 제어 문자와 DEL은 `\ooo`(8진 세 자리)다. 줄바꿈이 끝이 아닌 자리에 있으면 첫 줄을 `""`로 두고 줄바꿈마다 한 줄로 나눈다(gettext 관례).
  - 주석 줄(`#.`)은 줄바꿈에서 나누고, 탭을 뺀 제어 문자와 DEL을 `\ooo`로 쓴다(단독 `\r`이 범용 줄바꿈 도구에서 줄을 나누지 않게). 주석 안의 `\`는 그대로다.
  - 항목 사이는 빈 줄 하나다. 결정적이다(같은 입력 → 같은 byte).
  - 도구 호환은 LZ3j5에서 확인한다: `msgfmt -c` 머리 경고(`PO-Revision-Date`·`Last-Translator`·`Language-Team`), 문자 체계 태그의 `Language`(`zh-Hant` → 지금 `zh_Hant`, gettext 관례는 `@` 변이), polib의 `\ooo` 처리, msgid·msgstr 끝 `\n` 불일치(`msgfmt -c` 오류 — 항목 검사가 막는지).
- **CSV 쓰기**(LZ3j3a — `text-export --format=csv`).
  - 파일: UTF-8 BOM, 행 끝 CRLF(Excel이 바로 연다). 칸 안의 줄바꿈은 LF 그대로다(따옴표 안).
  - 칸은 Core `AppendCsvField`(`Core/Text/Csv.h` — 읽기 옆)로 쓴다. RFC 4180: 값에 `,`·`"`·CR·LF가 있거나 첫·끝 글자가 공백·탭이면 `"`로 감싸고 `"`는 `""`로 쓴다. 아니면 그대로다(빈 값은 빈 칸).
  - **수식 막기**: 값이 `'`를 0개 이상 앞세운 뒤 `=`·`+`·`-`·`@`·탭·CR로 시작하면 맨 앞에 `'` 하나를 붙인다. 가져오기는 `'`가 하나 이상 앞서고 그 뒤가 그 글자인 칸에서만 맨 앞 `'` 하나를 뗀다. 그래서 `=x` → `'=x` → `=x`, Excel이 표시용 `'`를 떼어 저장한 `=x`도 `=x`, 원래 `'=x`는 `''=x` → `'=x`이고, `'quoted'`처럼 뒤가 그 글자가 아닌 값은 붙이지도 떼지도 않는다. 한계: 원래 `'`로 시작하는 값(`'=x`, `'quoted'`)은 맨 앞 `'`를 숨기거나 떼는 도구를 거치면 `'` 하나를 잃는다(구조적 모호함 — 원문 칸이면 판정 8이 거부하고, 번역문은 그대로 들어온다). 공용 함수는 LocalizationTools `TextCsvFormat.h`다(쓰기 `AppendTextCsvCell`, 읽기 `TextCsvCellValue`).
  - 행 차례:
    1. `# Language: <태그>`(칸 하나 — 정규화한 태그 그대로, `pt-BR`).
    2. `# X-Rocks-Export-Id: <id>`.
    3. 머리 `key,area,source,translation,state,note,args,maxChars,used,previousSource,base`.
    4. 항목마다 한 행(키 byte 순, `--only`에 든 것).
  - 열 값:
    - `key`, `area`(키의 첫 segment — text-status와 같은 `TextKeyArea`), `source`(원문), `translation`(번역문 — 없으면 빈 칸), `state`(내보내기 상태 이름).
    - `note`: 메모. 검사 발견이 있으면 메모 뒤(메모가 있으면 LF 하나 뒤)에 발견마다 `error: <메시지>`·`warning: <메시지>` 줄을 LF로 잇는다(PO `#. error:`와 같은 내용).
    - `args`: 인자마다 `<이름>: number|text`를 LF로 잇는다(선언 순). `maxChars`: 한도(없으면 빈 칸).
    - `used`: 쓰인 자리 `<경로>:<행>`을 LF로 잇는다(PO `#:`와 같은 차례·최대 5개).
    - `previousSource`: PO `#|`과 같은 조건의 `translatedFrom`(아니면 빈 칸).
    - `base`: 보조 지문 `<16 hex> <8 hex 또는 ->`(PO `rocks-base`와 같은 값).
  - 결정적이다(같은 입력 → 같은 byte). 끝 행도 CRLF로 끝난다.
- **text-import**(LZ3j2 — PO, `RunTextImportCommand`, `LocalizationTools/TextImportCommandlet.h`). 7.5·7.9절 규칙의 구현이다.
  - 사용법: `text-import <파일> --culture=<태그> [--apply] [--trust-unbased] [--allow-clear] [--root=] [--project=]`.
    - 파일은 위치 인자 하나다(명령을 부른 폴더 기준, `\`는 `/`로 읽는다). 형식은 확장자(대소문자 무시)로 정한다: `.po`, `.csv`(LZ3j3b부터 — 그 전에는 "csv files are not supported yet"). `.xlf`·`.xliff`는 LZ3j4가 될 때까지 "xliff files are not supported yet" 사용법 오류이고, 다른 확장자도 사용법 오류다.
    - `--culture`는 필수이고 text-export와 같은 검사다. 파일 둘·같은 옵션 두 번·빈 값·모르는 인자는 사용법 오류다.
  - **파일 오류**: 아래는 아무것도 쓰지 않고 끝 줄 없이 종료 1이다. 오류 줄은 문법 오류가 `<파일>:<행>:<열>: error: …`, 머리·기록 오류가 `<파일>: error: …`, 파일 없음·언어 폴더 없음·원문 합치기 실패가 `text-import: error: …`다.
    - 파일이 없음, `MaxTextCatalogFileBytes`(64 MiB) 초과.
    - PO 문법 오류(아래 읽기 규칙), 풀어낸 문자열이 잘못된 UTF-8이거나 NUL을 담음.
    - 머리 항목(`msgctxt` 없는 `msgid ""`)이 없거나 둘이다(둘은 읽기 중에 찾으므로 문법 오류 꼴 — 둘째 머리 자리 `the file has two header entries`). 머리 `Content-Type`의 `charset`이 UTF-8이 아니다(대소문자 무시, `charset`이 없으면 UTF-8로 본다).
    - 머리 `Language`가 없거나, `_`를 `-`로 바꿔 정규화한 태그가 `--culture`와 다르다(7.9절 — 다른 언어 파일에 넣음은 파일 전체 거부. gettext `@` 변이는 태그가 아니라 거부된다). Poedit 같은 도구가 `Language: ko_KR`로 바꾸면 `--culture=ko-KR`이어야 하고 `ko`와는 다르다(언어 폴더가 다르다).
    - `X-Rocks-Export-Id`가 있는데 id 꼴(`YYYYMMDD-<8 hex>`)이 아니다.
    - 찾은 내보내기 기록이 형식을 어긴다(파싱 실패, 최상위 필드가 `format`·`culture`·`id`·`date`·`texts` 다섯이 아님, `format` 1이 아님, `culture`·`id`가 다름, 항목이 `sourceRevision`(16 hex)·`translation`(8 hex 또는 빈 값) 둘이 아님). 저장소 데이터가 깨졌으므로 고칠 때까지 멈춘다.
    - 어느 루트에도 언어 폴더가 없다(text-export와 같은 뜻의 줄), 원문 합치기 실패(text-export와 같은 줄).
  - **PO 읽기**:
    - UTF-8이고 첫 BOM은 건너뛴다. 줄 끝은 LF·CRLF다. 줄 앞 공백·탭은 건너뛰고, 빈 줄은 무시한다.
    - 주석: `#~`(옛 항목)은 통째로 무시하고, 그 앞에 모인 표지(`#, fuzzy`·`#. rocks-base:`)를 버린다(gettext는 옛 항목 앞의 표지를 접두 없이 쓴다 — 다음 항목으로 넘어가지 않게). `#`·`# …`(번역자 주석)·`#:`·`#|`도 무시한다. `#,`는 쉼표로 나눈 표지(앞뒤 공백 무시)이고 `fuzzy`만 본다. `#.`은 `rocks-base: ` 라벨 줄만 본다.
    - 키워드는 `msgctxt`·`msgid`·`msgid_plural`·`msgstr`·`msgstr[N]`이고 뒤에 공백과 문자열이 온다. 문자열만 있는 다음 줄들은 이어붙는다.
    - 항목은 `[msgctxt] msgid [msgid_plural] msgstr…` 차례다. 어기면 문법 오류다. 주석은 다음 항목 몫이다(`msgstr` 뒤의 주석·`msgctxt`·`msgid`가 새 항목을 연다). 파일 끝에 주석만 남으면 무시한다.
    - 문자열 이스케이프: `\\` `\"` `\n` `\t` `\r` `\a` `\b` `\f` `\v` `\'` `\?`, 8진 1–3자리, `\x` 16진 1–2자리. 그 밖의 이스케이프, 닫히지 않은 따옴표, 닫는 따옴표 뒤의 글자는 문법 오류다.
    - `msgid_plural`·`msgstr[N]`이 있는 항목은 그 항목만 거부한다("plural forms are not used; keep the ICU plural in msgstr" — 7.5절 ICU 복수형).
  - **항목 판정**: 머리가 아닌 항목마다 차례대로 보고 처음 맞는 것에서 멈춘다. 진단 자리는 그 항목의 `msgctxt` 줄(없으면 `msgid` 줄)이다.
    1. `msgctxt`가 없거나 키 문법(`IsValidTextKey`)이 아니면 거부한다.
    2. 같은 `msgctxt`가 파일에 두 번 이상이면 모두 거부한다(7.9절 — 파일 안 중복). gettext 복수형 항목(`msgid_plural`·`msgstr[N]`)도 여기서 거부한다.
    3. 원문에 없는 키는 거부한다(원문 항목이 필드 검사에서 거부된 키는 그 까닭을 적는다).
    4. `#, fuzzy`는 "검토 안 됨"이다(쓰지 않고 센다 — 번역자가 표지를 지우는 것이 확정이다, 7.5절).
    5. 빈 `msgstr`은 `--allow-clear`가 없으면 "비었음"이다(건드리지 않고 센다 — 7.9절 잃지 않기).
    6. 저장소의 그 키 언어 항목이 필드 검사 거부이거나 언어 파일 둘에 있으면 거부한다("fix it with text-check first"). 항목 검사 오류만 있는 항목은 대상이다(가져오기로 고친다). 그 키의 언어 항목이 없는데 그 언어의 파일 하나라도 통째로 거부됐으면(`rejectedFiles`) 거부한다(`text '<키>' has no <언어> entry, but a <언어> translation file is rejected and may have it; fix it with text-check first` — 거부된 파일에 그 항목이 있으면 새로 쓴 항목과 언어 파일 사이 중복이 된다).
    7. 기준 지문을 찾는다. 머리 id의 기록에 그 키가 있으면 그것, 없으면 항목의 마지막 `#. rocks-base: ` 줄 가운데 `<16 hex> <8 hex 또는 ->` 꼴인 것이다. 둘 다 없으면 `--trust-unbased`일 때 지금 저장소(원문 revision·번역문 해시)를 기준으로 하고, 아니면 "기준 모름"으로 거부한다.
       - 기록은 모든 루트의 `<언어>/Exports/<id>.json5`를 루트 순으로 찾아 첫 것을 쓴다. 기록에 그 키가 있으면 보조 지문은 보지 않는다(기록이 정본 — 기록에 없는 키만 보조 지문으로 간다).
       - 머리 id가 있는데 어느 루트에도 기록이 없으면 경고 줄 `text-import: warning: the export record <id> is not in any root; using the bases in the entries` 하나를 내고 보조 지문으로 간다(기록을 커밋하지 않은 저장소).
       - 기준 모름의 메시지는 `text '<키>' has no base (not in the export record and no rocks-base comment); export again or use --trust-unbased`다.
    8. `msgid`의 revision(`CodeTextSourceRevision`)이 기준 원문 revision과 다르면 거부한다("the msgid was changed after the export"). `--trust-unbased`로 지금 저장소를 기준으로 한 항목은 내보내기가 없었으므로 "the msgid is not the current source text"다.
    9. 기준 원문 revision이 지금 원문 revision과 다르면 거부한다("the source text changed after the export; export again" — 옛 원문 기준 번역).
    10. 저장소 번역문 해시(번역문이 없으면 없음)가 기준 번역 해시와 다르면: 가져온 번역문이 저장소 번역문과 같으면 "같음"(센다 — 번역문 없음과 빈 `msgstr`도 같음), 아니면 "충돌"이다. 충돌은 쓰지 않고 두 번역문을 PO 이스케이프로 나란히 보인다(`repository "…", file "…"` — 번역문 없음은 `(no translation)`, 빈 `msgstr`은 `(empty)`).
       - 같은 내보내기 파일을 번역자가 더 고쳐 다시 보내면 앞선 가져오기가 저장소를 바꿨으므로 고친 항목은 충돌이다(뜻한 동작 — 다시 내보내서 보낸다). 고치지 않은 항목은 같음이다.
    11. `--allow-clear`의 빈 `msgstr`은 저장소 번역문이 없으면 "같음", 있으면 "지움"이다.
    12. 가져온 번역문이 저장소 번역문과 같고 저장소 항목이 확정·지금 원문 기준이고 `state`가 `translated`·`reviewed`면 "같음"이다(검수 끝을 translated로 내리지 않는다). 낡은 번역·`needs-review`·확정 전 항목(내보내기가 `#, fuzzy`를 단 것)을 표지 없이 그대로 돌려준 것은 번역자가 표지를 지운 확정이므로 쓰고, 경고 `text '<키>' came back unchanged without the fuzzy flag; the old translation is confirmed for the current source`를 낸다(7.5절 — 표지를 버리는 도구면 여기서 보인다).
    13. 항목 검사(7.9절 — 지금 원문·`args`·`maxChars`, 검수 끝 아님)의 발견마다 진단을 낸다. 오류가 있으면 거부, 경고만 있으면 쓴다.
    14. 나머지는 "씀"이다.
  - **쓰기**:
    - 씀: `text`는 번역문, `translatedFrom`은 지금 원문, `state`는 `translated`, `accepted`는 번역문 해시다. 다른 필드는 그대로다.
    - 지움: `text`·`translatedFrom`·`accepted`를 빼고 `state: new`다.
    - 대상 파일은 그 키의 언어 항목이 있으면 그 파일이다. 없으면(text-sync 전) 원문을 처음 정의한 원문 파일과 같은 루트·domain의 `<Localization 폴더>/<언어>/<domain>.json5`이고, 파일이 없으면 만든다. 그 루트에 언어 폴더가 없으면 그 항목을 거부한다("<폴더> has no <언어> folder") — 가져오기도 언어를 더하지 않는다.
    - `--apply`면 파일마다 다시 읽어 검사 때와 같은지(머리 규칙, 대상 항목의 있음과 `text`·`translatedFrom`·`state` 값·있음) 본다. 달라진 항목은 거부한다("changed after it was checked; run text-import again"). 쓰는 모양은 text-sync·text-accept와 같다(키 byte 순, 필드 순). 다시 읽기와 파일 쓰기는 text-accept와 같은 공용 도움(`TextFileWriting`)이다.
    - 미리보기(기본)는 다시 읽지도 쓰지도 않고 같은 판정 줄을 낸다.
    - `--apply`는 거부·충돌이 있어도 통과한 항목을 쓴다(종료 코드가 1이 되어 알린다).
  - **출력**:
    - 진단(표준 오류): `<번역 파일>:<행>:<열>: error|warning: text '<키>' …`(자리는 판정 자리). 판정 1의 키가 없는 항목은 `the entry has no msgctxt (text key)`다. 언어 폴더 없는 루트는 `text '<키>' has no <언어> entry and <Localization 폴더> has no <언어> folder`, 다시 읽기에서 바뀐 항목은 `text '<키>' changed in <언어 파일> after it was checked; run text-import again`이다.
    - 표준 출력: 씀·지움마다 `imported <키> (<언어 파일>)`·`cleared <키> (<언어 파일>)`(미리보기는 `would import`·`would clear`), 끝 줄 `text-import <언어>: <N> imported, <N> cleared, <N> unchanged, <N> not reviewed, <N> empty, <N> conflicts, <N> refused`. 미리보기면 끝 줄 뒤에 ` (preview; add --apply to write)`를 붙인다. 언어 파일 경로는 text-sync처럼 저장소·프로젝트 기준이다.
    - 종료 0(충돌·거부 없음 — 검토 안 됨·비었음·같음은 정상), 1(충돌·거부가 하나라도, 파일 오류, IO·할당), 2(사용법).
  - 공용 부분: PO 이스케이프(`TextPoFormat` — text-export와 같은 함수), 기록 형식 상수와 id 꼴(`TextExportRecord`), 16 hex·8 hex 읽기(`TextWaivers`의 것).
  - 검토 표지가 쓸지 말지를 정한다(PO `#, fuzzy`, XLIFF `state`, CSV `state` 열). 도구가 표지를 버려 표지가 없는 항목(XLIFF `state` 없음·CSV `state` 빈 칸)이고 번역문이 저장소의 낡은 번역과 같으면 "검토 안 됨"이다(LD4 — LZ3j3·LZ3j4가 판정 4에 더한다). 쓰는 `state`는 형식과 상관없이 `translated`다(7.5절 — XLIFF `final`·`signed-off`도 `reviewed`로 올리지 않는다).
  - **CSV 읽기**(LZ3j3b). PO 읽기 자리에 들어가고, 판정·쓰기·출력은 위와 같다(다른 점만 적는다). 읽은 결과는 PO와 같은 항목 목록(`TextImportFile` — 키·원문·번역문·보조 지문·검토 표지·자리)이다.
    - 파일 오류(위 "파일 오류"와 같은 처리):
      - BOM을 뗀 나머지가 UTF-8이 아니면 `the file is not UTF-8; save it as CSV UTF-8`(Excel의 ANSI 저장), NUL이 있으면 `the file contains NUL`.
      - 따옴표 구조가 RFC 4180을 어기면 문법 오류다(`<파일>:<행>:<열>: error: …`): 따옴표로 시작하지 않은 칸 안의 `"`(`a quote is inside a cell that does not start with a quote`), 닫는 따옴표 뒤가 `,`·줄 끝·파일 끝이 아님(`unexpected text after the closing quote`), 닫히지 않은 따옴표(`the quote is not closed` — 자리는 연 따옴표). 검사를 통과한 파일만 Core `TryParseCsv`로 나눈다(관대한 읽기가 열을 조용히 삼키지 않게).
      - 머리 오류(`<파일>: error: …`): `the file has no Language row`, `the Language row has no value`, `the file has two Language rows`, 태그(`_`도 `-`로 받는다)가 `--culture`와 다름(PO와 같은 `the file is for the language '<값>', not <언어>`), `the file has two export id rows`, `the export id row has '<값>', which is not an export id`.
      - 머리 행 오류(`<파일>: error: …`): `the file has no header row`, `the header row needs the key and translation columns`(머리 행의 이름 있는 칸이 하나이고 `;`를 담으면 — 로캘이 `;` 구분자인 표 계산기 저장 — 끝에 `; save it with comma separators`를 붙인다), `the header row has the column <이름> twice`(이름은 정해진 표기 — `maxChars`).
    - 읽기는 `TextCsvReader.h`(`ReadTextCsv`), 항목 목록은 `TextImportFile.h`(PO 읽기 `ReadTextPo`도 같은 목록을 채운다 — 형식 몫은 PO 머리·CSV 주석 값과 항목 표지 `fuzzy`·`plural`·`overflow`·`state`뿐).
    - 행 사이 줄 끝은 CRLF·LF·CR을 받는다.
    - 칸마다 차례대로: 수식 막기의 읽기 규칙(맨 앞 `'` 하나 떼기 — "CSV 쓰기", CR도 수식 글자이므로 먼저), 그다음 칸 안의 CRLF·CR을 LF로 바꾼다(표 계산기가 칸 안 줄바꿈을 바꿔 저장해도 같은 값). 번역문은 항목 검사가 CR을 막으므로 잃는 것이 없다.
    - 주석 행: 첫 칸이 `#`로 시작하는 행이다. 머리 행 뒤에는 key 열이 첫 열이거나(키는 `#`로 시작할 수 없다) key 칸이 빌 때만 주석이다(열 순서를 바꾼 파일에서 첫 열 번역문이 `#`로 시작하는 행을 조용히 버리지 않게 — 그런 파일의 주석 행 안 쉼표는 칸을 나누므로 행이 거부된다). `# <이름>: <값>` 꼴에서 이름(ASCII 대소문자 무시, 앞뒤 공백 무시)이 `Language`·`X-Rocks-Export-Id`인 것만 본다. 다른 주석과 나머지 칸은 무시한다. 주석 행은 어디에 있어도 된다(표 계산기에서 정렬해도).
    - 빈 행(칸이 모두 빈 값)은 건너뛴다. 공백만 있는 칸은 빈 값이 아니다(키 없는 행으로 거부).
    - 머리 행: 주석·빈 행이 아닌 첫 행. 열 이름은 앞뒤 공백을 떼고 ASCII 대소문자를 무시한다. 모르는 열은 무시한다(번역자가 더한 열). 열 순서는 상관없다. 머리 폭은 이름이 빈 값이 아닌 마지막 칸까지다(표 계산기가 다시 저장하며 모든 행을 같은 폭으로 채워도 넘친 칸을 잡게).
    - 항목 행: 머리 뒤의 주석·빈 행이 아닌 행. 자리는 `<파일>:<행 시작 물리 줄>:1`이다.
      - `key` 칸이 키, `translation` 칸이 번역문, `source` 칸이 PO `msgid`(열이 없으면 판정 8을 건너뛴다 — 기준 원문 revision 검사 9는 한다), `base` 칸이 보조 지문(꼴이 아니거나 비면 없음 — PO와 같다), `state` 칸이 검토 표지다. 나머지 열은 읽지 않는다.
      - 칸이 머리 폭보다 적으면 없는 칸은 빈 값이다. 많고 넘친 칸에 빈 값이 아닌 것이 있으면 그 행을 거부한다(`the row of text '<키>' has more cells than the header row` — 따옴표 밖 쉼표로 열이 밀린 경우).
    - 판정 차이:
      - 1: 키 칸이 비면 `the row has no key`, 키 문법이 아니면 `key '<값>' is not a text key`.
      - 2: gettext 복수형이 없다(넘친 칸 거부가 여기다 — 중복 다음).
      - 4 대신: `state` 칸이 상태 이름(`translated`·`reviewed`·`needs-review`·`stale`·`unaccepted`·`new`·`rejected`)도 빈 칸도 아니면 거부한다(`text '<키>' has the state '<값>', which is not a text state`). CSV에는 fuzzy가 없다 — 번역문을 고친 것이 확정이다.
      - 8: 판정 9 뒤에 한다(기준 원문이 지금 원문일 때만 뜻이 있다). 원문 칸과 지금 원문을 같은 줄 끝 정규화(CRLF·CR → LF) 뒤 byte로 비교한다(코드 원문에 CR이 있어도 CSV로 가져올 수 있게). 다르면 `text '<키>' has a source cell that was changed after the export (a spreadsheet may change numbers and dates); export again`이다(Excel이 `1/2`·`00123`을 바꾼 경우도 여기서 막는다). `--trust-unbased`로 지금 저장소를 기준으로 한 항목은 `text '<키>' has a source cell that is not the current source text`다.
      - 12: 번역문이 저장소 번역문과 같고 저장소 항목이 확정·지금 원문 기준·`translated`·`reviewed`가 아니면(내보낼 때 낡음·확인 요청·확정 전), `state` 칸이 `translated`·`reviewed`일 때만 쓴다(번역자가 확정을 적은 것 — 경고 없음). 아니면 "검토 안 됨"이다(손대지 않고 돌려준 것 — LD4).

### 7.8 번역 미리보기

- 개발 빌드(에디터·Sandbox·게임 개발 빌드)는 언어별 JSON5 파일을 감시한다. 파일이 바뀌면 그 언어의 catalog를 다시 만들어 게시하고, 화면이 그 자리에서 바뀐다(8.3절 `OnTextRevisionChanged`).
- **미리보기에서 보이는 것**: `translatedFrom`이 지금 원문과 같은 번역, 그리고 손으로 고친 확정 전 번역(낡은 항목을 고친 경우 포함 — 고친 사람이 바로 봐야 하므로). 확정 전 항목은 키 보기(아래)에 "unaccepted"로 표시한다. 쿠킹·`--strict`는 확정 전 항목을 받지 않는다.
- **검사**: 감시로 읽는 항목도 7.9절 항목 검사를 거친다. 검사에 실패한 항목은 원문을 보이고 Error를 남긴다(그 항목만). 파일 전체가 파싱되지 않으면 그 파일은 이전에 읽은 내용을 유지하고 Error와 화면 알림(파일·행)을 낸다. 처음 읽을 때부터 파싱되지 않으면 그 파일의 항목은 없는 것으로 보고(원문이 보임) 같은 Error와 알림을 낸다. 어느 경우든 화면이 비거나 조용히 원문으로 바뀌지 않는다.
- 문구 위에 마우스를 두고 단축키(`Ctrl+Alt+K`, 개발 빌드만)를 누르면 그 문구의 키·영역·상태를 툴팁으로 보인다. 화면에서 본 문구가 어느 항목인지 찾는 데 쓴다(UE `-KEYS` 언어와 같은 목적).
- 레이아웃에서 잘린 문구는 개발 빌드에서 Warning으로 남긴다(글자 수 한도를 넘은 번역은 항목 검사가 거부한다 — 7.9절).

### 7.9 사람 오류 방어

번역자·개발자가 손으로 만지는 자리는 실수를 전제로 막는다(사용자 지시). 원칙: 잘못된 입력은 들어오는 문에서 거부하고, 거부는 위치와 이유를 사람이 읽는 말로 알리며, 이미 있는 좋은 데이터를 잃지 않는다.

**문은 하나의 검사.** 번역이 들어오는 길은 `text-import`·`text-accept`·손 편집 셋이다. 셋 다 같은 항목 검사(아래 표)를 거친다. 손 편집은 CI의 `text-check`와 개발 빌드 감시(7.8절)가 같은 검사를 한다. 쿠킹도 같은 검사를 다시 하고 하나라도 실패하면 쿠킹이 실패한다(7.6절).

**항목 검사.**

| 실수 | 검출 | 처리 |
|---|---|---|
| 인자 자리를 지우거나 이름을 바꾸거나 번역함(`{Count}` → `{개수}`) | 번역문 인자 이름 ⊆ 원문 인자 이름, 원문에 있는 인자가 빠짐 | 없는 이름 거부, 빠짐 경고(언어에 따라 생략 가능) |
| 인자 형식을 바꿈(숫자 인자에 `select`, Text 인자에 `number`·`plural`) | 원문 `args` 형식과 대조 | 거부 |
| plural·select 키워드를 번역함(`one` → `하나`), 중괄호 짝이 틀림 | 서식 문법 검사 | 거부 |
| select selector를 번역함(`female` → `여성` — 문법은 맞지만 항상 `other`가 됨) | 번역문 selector ⊆ 원문 selector ∪ {`other`} | 거부 |
| 전각 괄호·비슷한 문자(`｛｝`, `〔〕`)로 인자를 씀 | 원문에 없는 전각 괄호 안에 원문 인자 이름이 있음 | 거부, "use ASCII braces" |
| 그 언어에 필요한 복수 범주가 빠짐 | CLDR 범주 대조(5.5절) | 거부 |
| `josa`를 `ko`가 아닌 번역문에서 씀 | 언어 대조 | 경고 |
| 리치 텍스트 태그(UiToolkit 27장)를 깨거나 바꿈 | 번역문의 태그 집합·짝 = 원문 태그 집합 | 거부 |
| 앞뒤 공백·줄바꿈 수가 원문과 다름 | 비교 | 경고 |
| 보이지 않는 문자(제로폭, 제어 문자, 짝 없는 서로게이트), 잘못된 UTF-8 | 문자 검사 | 거부. 허용: 줄바꿈, 탭, ZWJ·ZWNJ, LRM·RLM(U+200E·U+200F), NBSP·NNBSP(U+00A0·U+202F), 변이 선택자(U+FE00–FE0F) |
| 원문을 그대로 복사해 둠 | 번역문 = 원문(대소문자·공백 무시) | 경고("untranslated copy"). 같아도 되는 말(`OK`)은 `state: reviewed`로 확정 |
| 다른 언어 파일에 넣음(`ja`에 한국어) | 파일의 언어 = `--culture`, 번역문 문자 체계가 언어와 맞는지(한글·가나·한자·라틴 비율) | 언어 불일치는 파일 전체 거부, 문자 체계 불일치는 경고 |
| 글자 수 한도 초과 | `maxChars` | 거부 |
| 알 수 없는 키, 같은 키 두 번 | 키 대조 | 그 항목 거부(파일 안 중복은 둘 다 거부) |
| 도구 소유 필드(원문 언어 파일 전체, 언어 파일의 키)를 고침 | 코드에서 다시 만든 값과 비교 | 손 편집은 `text-check` 오류, `text-sync`가 원래대로 되돌림 |

**실행 중 항목 검사**(LZ3c2c — `TextCatalog/TranslatedTextCheck.h` `TranslatedTextChecker`). 위 표에서 항목 하나만 보고 정할 수 있는 것을 한 곳에서 한다. `ReadCultureCatalog`(7.2절)가 쓰고, 뒤에 `text-check`·가져오기·`text-accept`·쿠킹이 같은 것을 쓴다. 문자 체계 비율과 복수 범주는 LZ4에서 더한다.

- 입력: 원문(서식 문구, `args` 선언, `maxChars` — 0은 한도 없음), 번역문, 언어 폴더 태그, 검수 끝(`state: reviewed`) 여부. 원문이 잘못된 UTF-8이거나 서식 문법에 어긋나거나 `args` 선언이 원문 서식의 사용과 어긋나면 InvalidArgument다(`ReadCultureCatalog`는 원문 항목을 읽을 때 이미 거부한다). view는 호출 동안만 빌린다.
- 결과: 발견 목록. 발견마다 종류·수준(Error = 거부, Warning)·영어 메시지다. 검사기 하나를 여러 항목에 다시 쓴다(안쪽 목록을 재사용).
- 규칙(검사 순서대로):
  1. 잘못된 UTF-8, 빈 번역문(원문이 비어 있지 않을 때 — 빈 화면 대신 원문이 보이게 `text`를 지우라고 알린다): 거부. 뒤 검사는 하지 않는다.
  2. 보이지 않는 문자: General_Category Cc(탭·줄바꿈 U+000A 제외 — CR도 거부), Cf, Zl, Zp와 Default_Ignorable_Code_Point(한글 채움 문자 U+3164 등 포함)를 거부한다. 허용 목록은 ZWNJ U+200C·ZWJ U+200D·LRM U+200E·RLM U+200F·ALM U+061C(아랍어)·CGJ U+034F(히브리어 등)·변이 선택자 U+FE00–FE0F·이체자 선택자 U+E0100–E01EF(일본어 IVS)·몽골 자형 선택자 U+180B–180F다(NBSP·NNBSP는 Zs라 걸리지 않는다). 메시지에 `U+XXXX`와 byte 위치를 적는다. 처음 하나만 알린다.
  3. 서식 문법(5.2절): 어긋나면 거부(오류 이름과 byte 위치). 서식 구조가 필요한 규칙(4–8, 12)은 하지 않고 나머지(9–11)는 한다.
  4. 인자 이름: 원문에 없는 이름마다 거부, 그다음 원문 인자가 번역문에 없으면 이름마다 경고.
  5. 인자 형식: 기대 형식은 원문 `args` 선언이고, 선언이 없으면 원문 서식의 사용(5.3절 — Any는 제약 없음)이다. 번역문 사용이 Number(number·plural·selectordinal)인데 기대가 text이거나, Text(select)인데 기대가 number면 거부.
  6. select selector: 번역문 select의 selector마다 원문의 같은 이름 select selector(여럿이면 합) ∪ {`other`}에 없으면 거부(원문에 그 이름의 select가 없으면 `other`만 된다).
  7. 전각 괄호: 여는 글자 `｛`(U+FF5B)·`﹛`(U+FE5B)·`〔`(U+3014)·`〘`(U+3018)·`⦃`(U+2983)부터 짝 닫는 글자까지의 안쪽(겹치면 닫는 글자에 가장 가까운 여는 글자부터, 첫 `,`·`，` 앞, 앞뒤 공백 글자(규칙 10의 집합) 뺀 것)이 원문 인자 이름이고, 원문에 그 여는 글자가 없으면 거부("use ASCII braces").
  8. josa: 번역문에 josa 자리가 있고 언어 태그의 언어가 `ko`가 아니면 경고.
  9. 리치 텍스트 태그(UiToolkit 27장 문법 — `RichTextMarkup`): 원문과 번역문의 태그 종류(이름·자체 닫힘·속성 이름과 값 — 속성은 적힌 순) 집합이 같아야 한다. 개수는 보지 않는다(복수 case마다 같은 태그가 되풀이된다). 다르면 거부, 메시지에 처음 다른 태그 이름. 짝이 깨진 태그는 글자가 된다: 그 종류가 다른 자리에 남아 집합이 같아도, 태그를 벗긴 글자의 태그 모양(`<` 뒤 이름 글자나 `/`)이 원문보다 많으면 거부한다(원문에 없던 `<3` 같은 글자도 걸린다).
  10. 앞뒤 공백: 앞과 뒤의 공백 글자(공백·탭·줄바꿈·NBSP·NNBSP·U+3000) 수가 원문과 다르면 경고.
  11. 원문 복사: 공백 글자를 빼고 단순 case folding한 코드 포인트열이 원문과 같으면 경고("untranslated copy"). 검수 끝 항목과, 원문의 서식 밖 글자(태그를 벗기고 중괄호 깊이가 짝수인 자리)에 문자(L*)가 없는 항목(`{Count}`·`{A}/{B}` — 같을 수밖에 없다)은 내지 않는다.
  12. 글자 수 한도: `maxChars`가 있고 번역문의 서식 밖 글자 수(`TextPatternOutline::LiteralChars` — `Loc`의 `maxChars`와 같은 셈, 선택 인자는 가장 긴 case)가 넘으면 거부.

**옛 기준과 충돌.**

- 가져오는 항목마다 기준 지문(7.5절)을 본다. 내보내기 id로 내보내기 기록을 찾고, 없으면 항목의 보조 지문을 쓴다. 둘 다 없으면 "기준 모름"으로 보고하고 쓰지 않는다(`--trust-unbased`로만 쓴다).
- 원문이 그사이 바뀐 항목: 거부(옛 원문 기준 번역).
- 저장소의 번역문이 그사이 바뀐 항목(다른 번역자가 먼저 넣음): 충돌로 보고하고 쓰지 않는다. 두 번역문을 나란히 보인다. 어느 쪽을 쓸지는 사람이 다시 가져오기로 정한다.

**잃지 않기.**

- 가져오기는 번역을 지우지 않는다. 빈 번역문은 "건드리지 않음"이다(`--allow-clear`일 때만 지운다).
- 없어진 키의 번역은 `Retired.json5`에 보관했다가 같은 원문이 다시 생기면 되살린다(7.3절 7).
- 파일 쓰기는 임시 파일 → 이름 바꾸기로 한다. 도중에 실패해도 파일이 반쯤 쓰인 상태로 남지 않는다.
- `--apply` 뒤에는 바뀐 항목 수·언어·파일별 요약을 출력한다. 저장소의 diff가 최종 확인 수단이다(번역 변경도 커밋 리뷰를 거친다).

**표 계산기(CSV) 부작용.**

- 내보낼 때 `=`·`+`·`-`·`@`·탭·CR로 시작하는 칸(앞의 `'`는 건너뛰고 본다)은 앞에 `'`를 붙여 수식으로 해석되지 않게 한다. 가져올 때 `'` 뒤가 그 글자인 칸만 맨 앞 `'` 하나를 뗀다(Excel이 표시용으로 떼어 저장한 경우도 같은 결과 — 규칙은 7.7절 "CSV 쓰기").
- Excel이 `1/2`를 날짜로, `00123`을 숫자로 바꾸는 일은 CSV로 막을 수 없다(`.xlsx`는 만들지 않는다 — 12장). 원문 칸이 바뀐 행은 가져오기가 거부한다(판정 8 — "export again"). 번역문 칸이 바뀐 것은 항목 검사(숫자·인자)가 잡는 만큼만 막는다.
- 열 이름으로 읽는다(열 순서가 바뀌어도 된다). 필수 열(`key`·`translation`)이 없으면 파일 전체 거부.
- 줄바꿈은 CRLF·LF·CR을 받아 LF로 바꾼다. UTF-8 BOM은 있어도 없어도 된다. UTF-8이 아니면(Excel의 ANSI 저장) 파일 전체 거부하고 "save it as CSV UTF-8"을 알린다.

**출시 문.** 출시 언어는 쿠킹 전에 `text-check --strict`를 통과해야 한다: 거부 0, `new` 0, `needs-review` 0, 확정 전 0. 경고는 `Waivers.json5`에 키·이유·**그때의 원문 revision과 번역문 해시**와 함께 승인한다. 원문이나 번역문이 바뀌면 승인이 풀린다.
