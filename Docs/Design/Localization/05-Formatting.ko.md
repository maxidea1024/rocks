## 5. 서식

### 5.1 방향

서식 문법은 ICU MessageFormat의 부분집합이다(LD5). 번역 도구(Crowdin·Lokalise·Weblate·Phrase 등)가 읽고, 번역자가 이미 아는 문법이다. 한국어 조사만 Rocks가 `josa` 인자 형식으로 더한다. UE 전용 문법(`{n}|plural(one=..)`, `|hpp` — TF 995–998행)은 따르지 않는다.

### 5.2 문법

```text
message    := ( literal | argument )*
argument   := '{' name '}'
            | '{' name ',' 'number' [ ',' '::group-off' ] '}'
            | '{' name ',' 'plural' ',' cases '}'
            | '{' name ',' 'selectordinal' ',' cases '}'
            | '{' name ',' 'select' ',' cases '}'
            | '{' name ',' 'josa' ',' particle '}'
cases      := ( selector '{' message '}' )+          ; 'other'가 반드시 있어야 한다
selector   := 'zero' | 'one' | 'two' | 'few' | 'many' | 'other' | '=' digits   ; plural·selectordinal
            | identifier                                                      ; select
name       := [A-Z][A-Za-z0-9]*                      ; PascalCase, 64바이트 이하
```

- **번역되는 문구는 모두 패턴이다.** 코드 문구(C++·Sparks `Loc`), 에셋 문구, 그 번역문은 인자가 없어도 이 문법으로 해석한다(ICU와 같다). 그래서 `'{'`는 언제나 `{`로 보이고, 원문과 번역문의 따옴표 처리가 같다. 노드의 패턴 표지(4.4절)가 이것을 정한다.
- **패턴이 아닌 것**: Invariant(`Invariant`·`FromValue`)와 메타데이터 문구(6.2절)는 글자 그대로다. `{`가 든 고정 문구는 `Invariant("{")`로 쓴다. `Invariant`를 `Format`의 패턴으로 쓰면 그때만 패턴으로 읽고, 문법이 틀리면 코드 문구 계약 위반과 같이 처리한다(4.6절).
- **에셋 문구의 원문**은 디자이너가 입력한다. 인스펙터의 Text 편집기가 확정할 때 문법을 검사해 틀리면 확정하지 않고 위치와 이유를 보인다. `text-check`도 에셋 원문을 검사한다(7.4절).
- `plural`·`selectordinal` 안의 `#`는 그 숫자를 현재 언어 표기로 쓴 것이다.
- 따옴표는 ICU의 `DOUBLE_OPTIONAL` 규칙이다: `'`가 `{`·`}` 앞(그리고 `plural`·`selectordinal` 바로 아래 case 문구에서는 `#` 앞)에 올 때만 인용을 시작해 다음 홀로 선 `'`까지 글자 그대로이고(닫지 않으면 끝까지), `''`는 따옴표 하나다(인용 안에서도). 그래서 `Don't`는 그대로 쓴다. ICU의 `|`는 ChoiceFormat 전용이라 받지 않으므로 특별하지 않다(개정 4 정정 — LD29). 지금 `Text::Format`의 `{{`·`}}`는 없앤다(이제 문법 오류).
- `#`는 `plural`·`selectordinal`의 case 문구 바로 아래에서만 그 숫자다. 그 안에 든 `select`의 case 문구에서는 글자다(ICU와 같다).
- 인자 자리 안 공백(스페이스·탭·줄바꿈)은 넘어간다(`{ Count , number }`). `select`의 selector는 `[A-Za-z0-9_]+`다. 선택 인자 하나의 case는 `MaxTextFormatCases`(32)까지다.
- 같은 이름을 숫자 자리(`number`·`plural`·`selectordinal`)와 글자 자리(`select`)에 같이 쓰면 문법 오류다(`{Name}`·`josa`는 어느 쪽과도 맞는다).
- **구현(LZ1c)**: 파서는 `Localization/TextPattern.h`의 constexpr 파서 하나다. 검사 모드(`CheckTextPattern` — 인자 목록과 오류 위치, `ValidateTextPattern` — 문법만)와 출력 모드(`RenderTextPattern` — 처리기가 글자·값·case 선택을 낸다)가 같은 코드를 지난다. `Loc`의 컴파일 때 검사, intern 때 인자 목록, `Format` 대조, 해석이 모두 이것을 쓴다. 오류 종류는 `TextPatternError`(위치 포함)다.
- **구조 꺼내기(LZ3c2a)**: 번역문 항목 검사(7.9절)는 원문과 번역문의 구조를 비교한다. 검사 모드 파서는 처리기에 선택 hook 둘을 부른다 — 값 자리마다(`{Name}`·`number`·`josa`의 표기와 원문 위치), 선택 인자마다(종류와 case 배열 — selector·`=N`·본문 위치). 처리기가 hook을 정의하지 않으면 부르지 않는다(`if constexpr` — `Loc` 컴파일 때 검사와 intern의 비용·코드가 그대로). `TextPatternOutline`(공개, 문구 allocator)이 hook으로 인자(이름·사용)·값 자리·선택 인자와 selector·서식 밖 글자 수를 모은다. 보는 뷰는 읽은 문구를 빌린다.
- 인자 이름은 PascalCase다. Sparks의 이름 있는 인자 라벨(PascalCase)과 같은 표기여서 원문의 `{Current}`와 스크립트의 `Current: hp`가 글자 그대로 맞는다(6.3절). C++도 같은 규칙이다.
- `{N, number, ::group-off}`는 묶음 기호 없이 쓴다(연도, ID). ICU 숫자 skeleton 가운데 이것만 받는다.
- 중첩은 `MaxTextFormatDepth`(8)까지다. `plural`의 `offset:`과 ICU의 `spellout`·`date`·`time`·`duration`은 받지 않는다(날짜·시각은 후속 — 11.3절).
- 코드 원문 문법은 `Loc`이 컴파일 때(4.5절), 에셋 원문은 입력할 때(위), 번역문은 들어오는 문(7.9절)이 검사한다. 이진 catalog에는 검사를 통과한 번역문만 있다. 개발 중 JSON5를 바로 읽을 때의 처리는 7.8절이다.

### 5.3 인자 형식과 값

| 형식 | 받는 값 | 결과 |
|---|---|---|
| `{Name}` | Text | 그 Text를 현재 언어로 푼 것 |
| `{Name}` | 숫자 | `{Name, number}`와 같음 |
| `{Name, number}` | 숫자 | 언어별 숫자 표기(묶음 기호, 소수점) |
| `{Name, number, ::group-off}` | 숫자 | 묶음 기호 없음 |
| `{Name, plural, ...}` | 숫자 | 언어의 기수 복수 범주로 고른 case. `=N`이 먼저 |
| `{Name, selectordinal, ...}` | 숫자 | 언어의 서수 범주로 고른 case |
| `{Name, select, ...}` | Text(Invariant) | 값 문자열과 같은 selector, 없으면 `other` |
| `{Name, josa, 을}` | Text·숫자 | 5.4절 |

형식에 맞지 않는 값은 `Format` 때 계약 위반이다(4.6절).

### 5.4 한국어 조사(josa)

- **LZ1c 상태**: 문법(조사 목록 검사 포함)은 LZ1c에서 받고, 해석은 아래 "그 밖" 표기(두 형태 함께 — `을(를)`, `(으)로`)를 늘 쓴다. 받침 판정은 LZ4에서 더한다(11장 LZ4 행).
- 쓰는 법: `{Name}{Name, josa, 을}`. 조사 쌍의 어느 쪽을 적어도 같다(`을`·`를` 모두 을/를 쌍).
- 쌍: 을/를, 이/가, 은/는, 와/과, 으로/로, 아/야, 이랑/랑, 이나/나, 이며/며, 이여/여. 목록 밖 조사(에게, 에서, 의 등)는 받침과 무관하므로 번역문에 그대로 쓴다.
- 고르는 법: 인자를 푼 결과의 마지막 글자를 본다. 닫는 괄호·따옴표·공백은 건너뛴다.
  - 한글 음절: 받침이 있으면 앞 형태(을, 이, 은, 과, 으로, 아, 이랑, 이나, 이며, 이여), 없으면 뒤 형태. `으로/로`는 받침이 ㄹ이면 `로`.
  - 숫자: 읽는 소리로 본다. 0(영)·1(일)·3(삼)·6(육)·7(칠)·8(팔)은 받침 있음, 2·4·5·9는 없음. `으로/로`는 1·7·8(ㄹ)이 `로`.
  - 그 밖(라틴 문자, 기호, 빈 값): 두 형태를 함께 쓴다(`을(를)`, `(으)로`). 틀린 조사를 고르지 않기 위해서다.
- `josa`는 언어와 무관하게 동작하지만 한국어 번역문에서만 쓰는 것을 권한다. `ko`가 아닌 번역문의 `josa`는 경고다(7.9절).

### 5.5 언어 규칙: CLDR 생성 표

- 복수 범주(기수·서수), 숫자 기호(소수점·묶음 기호·묶음 크기·숫자 체계), 언어 태그의 정규화와 부모 사슬(8.2절)은 **CLDR 데이터에서 생성한 표**로 Localization 안에 둔다(LD12).
- 이유: vendored ICU는 `source/common`만 가져왔고 복수 규칙(`plurrule`)·숫자 서식(`number_*`)이 있는 i18n 라이브러리가 없다(`ThirdParty/Icu/ThirdParty.json` notes). i18n을 들이면 RTTI 예외 범위와 모바일 바이너리 크기가 커지고, IcuData는 TextLayoutBackend가 프로세스 전역으로 등록해 두 번째 등록자와 부딪친다. 필요한 것은 규칙 표 몇 개뿐이다.
- 데이터는 `Core/Source/ThirdParty/CldrData`(cldr-json release zip에서 쓰는 파일만 byte 그대로, ThirdParty.json에 판·해시·라이선스 Unicode-3.0, `embeddedIn` Localization)로 vendoring한다. 판은 vendored ICU(79.1)와 같은 CLDR 49다. LZ3b는 `cldr-core/supplemental`의 `likelySubtags.json`·`parentLocales.json`·`aliases.json`을, LZ4는 `plurals.json`·`ordinals.json`·언어별 `numbers.json`을 더한다.
- C# 생성기(`Rocks.Tooling.Checks` `CldrTables`)가 `Core/Source/Runtime/Localization/Private/CldrTables.generated.h`를 만들어 저장소에 둔다(Unicode 표와 같은 방식 — 빌드 때 만들지 않는다). `Rocks.ToolTests cldr-tables --root . --write`로 다시 만들고, 정책 검사 `cldr-tables`가 저장소 파일이 원본으로 만든 결과와 byte 단위로 같은지 본다. 원본 해시가 manifest와 다르면 만들지 않는다. 복수 규칙은 언어별 조건식을 C++ 함수로(피연산자 n·i·v·w·f·t·e — CLDR 규칙 문법, LZ4), 언어 태그 표(LZ3b)와 숫자 기호는 정렬된 표로. 생성은 결정적이다.
- 언어 태그 표(LZ3b)는 태그를 32-bit 하나로 묶는다: 언어(2–3 글자, 글자마다 5 bit) 15 bit, 문자 체계 번호 8 bit, 지역 번호 9 bit(번호는 생성 표의 정렬된 코드 목록 위치 + 1, 0은 없음). CLDR 49에서 likely subtags 7,868개·parentLocales 198개·한 subtag 언어 별칭 437개·대체가 하나인 지역 별칭 317개(ISO alpha-3 키는 BCP 47 지역 문법이 아니라 뺀다)이고, 문자 체계 182개·지역 296개다. 표 크기는 항목마다 8 byte(약 70 KB)다. likely 값의 언어가 und인 항목(`und-Cpmn` → `und-Cpmn-CY`)도 그대로 둔다. 생성기는 언어가 3 글자를 넘거나, 문자 체계 255개·지역 511개를 넘거나, parentLocales에 고리가 있거나, 원본 해시·CLDR 판이 manifest와 다르면 실패한다.
- 그래서 서버·도구·Sandbox 모두 같은 규칙으로 돈다(LR12).
- LZ1–LZ3 동안(생성 표 전)은 영어 규칙만 손으로 쓴 임시 구현이다: 기수 one = 정수 1, 서수 one(n%10=1, n%100≠11)·two(n%10=2, n%100≠12)·few(n%10=3, n%100≠13)·other, 숫자는 `,` 묶음 3자리와 `.` 소수점. 다른 언어로 `SetCulture`하면 `Unsupported`다. LZ4가 이것을 생성 표로 바꾼다.
- 넣는 언어 범위는 CLDR "modern" 범위 전부다(규칙 표는 작다 — 크기는 LZ4에서 재서 기록).
- 대소문자 변환·정렬 비교·날짜는 이 표로 하지 않는다(후속 — 11.3절).

```cpp
// Localization 모듈
enum class PluralCategory : uint8 { Zero, One, Two, Few, Many, Other };

// 서식에 쓰는 숫자다. 정수는 그대로, 실수는 표시할 소수 자리와 함께 보관한다(CLDR 피연산자
// v·f를 정하려고). 실수의 소수 자리 기본값은 최소 0·최대 3이다.
struct TextNumber {
    enum class Kind : uint8 { SignedInteger, UnsignedInteger, Real };
    Kind kind = Kind::SignedInteger;
    int64 signedValue = 0;
    uint64 unsignedValue = 0;
    double realValue = 0.0;
    uint8 minFractionDigits = 0;
    uint8 maxFractionDigits = 3;
};

// 한 언어의 규칙이다. CLDR 생성 표를 가리키는 가벼운 핸들이다.
class CultureRules {
public:
    static Result<CultureRules> Find(StringView normalizedCulture) noexcept;  // 없으면 NotFound
    PluralCategory Cardinal(const TextNumber& value) const noexcept;
    PluralCategory Ordinal(const TextNumber& value) const noexcept;
    // out은 문구 allocator의 String이다. 실패하지 않는다(할당 실패는 Fatal — 4.8절).
    void FormatNumber(const TextNumber& value, bool grouping, String& out) const noexcept;
    Span<const PluralCategory> CardinalCategories() const noexcept;   // 번역문 검사용
    Span<const PluralCategory> OrdinalCategories() const noexcept;
};
```

### 5.6 해석

```cpp
// 해석에 쓸 상태 한 묶음이다(8.3절 TextService가 만든다). 불변 데이터의 공유 핸들이라 복사가
// 싸고(참조 계수) 여러 스레드에서 같이 읽어도 된다.
class TextContextSnapshot {
public:
    Span<const CatalogSnapshot> Chain() const noexcept;  // 언어 사슬 순서의 catalog(8.2절)
    const CultureRules& Rules() const noexcept;
    uint64 Revision() const noexcept;                    // 8.3절
private:
    SharedPtr<const detail::TextContextData> data_;
};

Result<String> ResolveText(const Text& text, const TextContextSnapshot& context,
                           TextResolveLimits limits = {}) noexcept;
```

- 지금 `ResolveText(allocator, text, snapshot, limits)`를 바꾼다. allocator를 빼고(4.8절) 언어 규칙을 받는다.
- **LZ1e 구현**(`Localization/TextContext.h`):
  - `TextContextSnapshot::Create(culture, chain)`이 언어 태그(빈 태그는 InvalidArgument — LZ3f1, 9.3절)와 사슬(최대 `MaxTextCultureChain` = 8, 유효한 `CatalogSnapshot`만 — 아니면 InvalidArgument)을 붙잡고 **프로세스 전역 계수에서 새 revision**을 받는다(8.3절 — 게시할 때마다 새 snapshot을 만든다). 빈 사슬도 된다(원문 언어 게시).
  - `TextContextSnapshot::Source()`는 원문 언어(빈 사슬, `Culture()` `en`)이고 revision이 `SourceTextContextRevision` = 1로 고정이다(계수는 2부터). 정적 저장소의 프로세스 수명 객체라 할당하지 않는다.
  - 기본 생성 snapshot은 무효다(`IsValid` 거짓, revision 0). `ResolveText`에 넘기면 InvalidArgument다 — 조용히 원문이 되지 않는다(LR10). 원문이 필요한 자리는 `Source()`를 쓴다. 기본 생성자는 explicit이라 옛 관용구 `ResolveText(text, {})`는 컴파일 오류다.
  - 복사는 원자 참조 계수 하나다(실패하지 않는다). 데이터는 `Create`를 부른 스레드의 문구 allocator에 둔다(시험 override를 따른다 — 4.8절). 누수 계수(`liveObjects`)에 든다.
  - 반환은 `Result<ResolvedText>`(문자열과 진단)다 — 위 코드의 `Result<String>`이 아니다. 진단을 쓰는 곳(시험·셸 Warning)이 있다.
  - `Rules()`(`CultureRules`)는 LZ4에서 더한다. 그때까지 숫자·복수형은 임시 영어 규칙이다.
  - **사슬 조회**: 문구마다 사슬 앞에서부터 보며 같은 TextId이고 sourceRevision이 맞는 첫 번역을 쓴다. 맞는 번역이 없으면 원문이다. 어느 단계에 같은 TextId가 있었으면 stale, 없었으면 missing을 하나 센다. **빈 사슬(원문 언어)은 찾지 않고 세지 않는다**(원문이 정상 표시다 — 전에는 무효 catalog가 missing을 셌다). catalog 조회 작업량은 단계마다 이진 탐색 한 번이 1이다(빈 catalog 단계는 찾지 않아 0 — LZ3a, 7.6절).
  - (언어, TextId)마다 한 번 남기는 로그(8.7절)는 TextService와 함께 LZ3에서 한다. 그때 낡음·없음이 난 사슬 단계도 진단에 싣는다(전의 `ResolveLocalizedText` Warning은 LZ2c2에서 함께 지웠다. LZ2c2부터 LZ3까지는 번역이 낡거나 없어 원문으로 떨어져도 로그가 없다 — 이 기간에는 번역 catalog를 싣지 않으므로 드러나는 일이 없다).
- Format 이력은 패턴과 인자 값(Text·숫자)을 그대로 가지고 있으므로, 언어가 바뀌면 같은 이력을 새 catalog·규칙으로 다시 푼다. 복수형·조사도 다시 고른다.
- 진단(`missingTranslations`·`staleTranslations`)은 지금과 같다. 로그는 (언어, TextId)마다 한 번만 남긴다(같은 문구가 매 프레임 Warning을 내지 않게, 8.7절).
- 결과가 `Result`인 것은 해석 한도(`TextResolveLimits` — 깊이·작업량) 초과 때문이다. 할당 실패는 Fatal이다(4.8절).
- 작업량 단위: catalog 조회는 이진 탐색 한 번이 1이다(LZ3a 전에는 항목마다 1이었다 — 7.6절).
- **LZ1c 해석 규칙**:
  - Localized(코드·에셋 문구)와 그 번역은 인자가 없어도 서식으로 읽는다. Invariant·`FromValue`·`Text::Integer`는 글자 그대로다(노드의 패턴 표지 `patternSyntax` — Localized만 참, 메타데이터 문구의 글자 그대로 Localized는 LZ5).
  - 숫자 인자(`Format`에 넘긴 정수·실수)는 `Number` 이력이고 임시 영어 규칙으로 쓴다: 정수부 3자리 묶음 `,`, 소수점 `.`, 실수는 소수 3자리까지 반올림 후 끝 0을 뗀다, NaN은 `NaN`, 무한대는 `∞`. `{N}`·`{N, number}`는 묶음, `::group-off`는 묶음 없음. `Text::Integer`는 ASCII 고정 표기 그대로다(인자로 넘겨도).
  - 복수 범주와 `=N`은 표시되는 값(CLDR 피연산자 i·v)으로 고른다: 1.0은 `1`(one), 1.5는 other, 0.9996은 `1`(one), 절댓값으로 본다(-1도 one). `=N`이 범주보다 먼저다. 반올림해 0이 된 음수(-0.0, -0.0001)는 `-0`으로 보이고(ICU 기본 부호 표시와 같다) `=0`에 맞는다.
  - `select`는 인자 Text를 지금 언어로 푼 문자열과 selector를 비교한다(없으면 `other`).
  - 값이 없는 인자 자리(인자 없이 쓴 서식 문구 등)는 그 자리 원문(`{Name}`)을 그대로 두고 진단 `missingArguments`를 센다.
  - 번역의 문법이 틀리면 원문으로 대신하고 `invalidTranslations`를 센다. 데이터 원문까지 틀리면 원문 글자 그대로다. 문법은 출력 전에 검사하므로(`RenderTextPattern`) 틀린 번역이 남긴 출력·진단은 없다.
  - 출력은 case를 배열로 모으지 않는다: 선택 인자는 끝까지 읽어 원문 자리를 얻고, 처리기에 고를 기준(같은 `=N` 값·범주 이름·select 값)을 물은 뒤 다시 읽으며 고를 위치만 기억한다(중첩된 Text를 풀며 깊어지는 스택에 case 배열이 쌓이지 않게 — LZ1c 리뷰).
  - 작업량: 서식 원문 byte를 두 번(검사와 출력), 결과 출력 byte를 한 번 센다(Localized "x" 하나 = 노드 1 + catalog 1 + 읽기 2 + 출력 1). 고른 case는 중첩 깊이만큼 더 읽힐 수 있으나 `MaxTextFormatDepth`로 묶인 상수 배다.
