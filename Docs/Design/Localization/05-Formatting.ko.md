## 5. 서식

### 5.1 방향

서식 문법은 ICU MessageFormat의 부분집합이다(LD5). 번역 도구(Crowdin·Lokalise·Weblate·Phrase 등)가 읽고, 번역자가 이미 아는 문법이다. 한국어 조사만 Rocks가 `josa` 인자 형식으로 더한다. UE 전용 문법(`{n}|plural(one=..)`, `|hpp` — TF 995–998행)은 따르지 않는다.

### 5.2 문법

```text
message    := ( literal | argument )*
argument   := '{' name '}'
            | '{' name ',' 'number' [ ',' ( '::group-off' | 'percent' | 'currency' ) ] '}'
            | '{' name ',' 'date' [ ',' ( 'short' | 'medium' | 'long' | 'full' | '::' dateFields ) ] '}'
            | '{' name ',' 'time' [ ',' ( 'short' | 'medium' | 'long' | 'full' | '::' timeFields ) ] '}'
            | '{' name ',' 'duration' '}'
            | '{' name ',' 'plural' ',' cases '}'
            | '{' name ',' 'selectordinal' ',' cases '}'
            | '{' name ',' 'select' ',' cases '}'
            | '{' name ',' 'josa' ',' particle '}'
cases      := ( selector '{' message '}' )+          ; 'other'가 반드시 있어야 한다
selector   := 'zero' | 'one' | 'two' | 'few' | 'many' | 'other' | '=' digits   ; plural·selectordinal
            | identifier                                                      ; select
dateFields, timeFields := 5.9절 표의 이름          ; 예: yMMMd, hm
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
- 중첩은 `MaxTextFormatDepth`(8)까지다. `plural`의 `offset:`과 ICU의 `spellout`은 받지 않는다. `date`·`time`의 skeleton은 정한 목록만 받는다(5.9절).
- 코드 원문 문법은 `Loc`이 컴파일 때(4.5절), 에셋 원문은 입력할 때(위), 번역문은 들어오는 문(7.9절)이 검사한다. 이진 catalog에는 검사를 통과한 번역문만 있다. 개발 중 JSON5를 바로 읽을 때의 처리는 7.8절이다.

### 5.3 인자 형식과 값

| 형식 | 받는 값 | 결과 |
|---|---|---|
| `{Name}` | Text | 그 Text를 현재 언어로 푼 것 |
| `{Name}` | 숫자 | `{Name, number}`와 같음 |
| `{Name, number}` | 숫자 | 언어별 숫자 표기(묶음 기호, 소수점) |
| `{Name, number, ::group-off}` | 숫자 | 묶음 기호 없음 |
| `{Name, number, percent}` | 숫자(비율 — 0.25) | 언어별 백분율(`25%`, 5.7절) |
| `{Name, date, medium}`·`{Name, time, short}` | 날짜·시각 | 언어별 날짜·시각(5.7절) |
| `{Name}` | 날짜·시각 | `{Name, date, short} {Name, time, short}`와 같음 |
| `{Name, duration}`·`{Name}` | 기간 | 언어별 `1:02:03`(5.8절) |
| `{Name, number, currency}`·`{Name}` | 금액 | 언어별 통화 표기(5.8절) |
| `{Name, plural, ...}` | 숫자 | 언어의 기수 복수 범주로 고른 case. `=N`이 먼저 |
| `{Name, selectordinal, ...}` | 숫자 | 언어의 서수 범주로 고른 case |
| `{Name, select, ...}` | Text(Invariant) | 값 문자열과 같은 selector, 없으면 `other` |
| `{Name, josa, 을}` | Text·숫자 | 5.4절 |

형식에 맞지 않는 값은 `Format` 때 계약 위반이다(4.6절).

### 5.4 한국어 조사(josa)

- **LZ1c 상태**: 문법(조사 목록 검사 포함)은 LZ1c에서 받고, 해석은 아래 "그 밖" 표기(두 형태 함께 — `을(를)`, `(으)로`)를 늘 썼다. 받침 판정은 LZ4c에서 더했다(아래 "LZ4c 구현 규칙").
- 쓰는 법: `{Name}{Name, josa, 을}`. 조사 쌍의 어느 쪽을 적어도 같다(`을`·`를` 모두 을/를 쌍).
- 쌍: 을/를, 이/가, 은/는, 와/과, 으로/로, 아/야, 이랑/랑, 이나/나, 이며/며, 이여/여. 목록 밖 조사(에게, 에서, 의 등)는 받침과 무관하므로 번역문에 그대로 쓴다.
- 고르는 법(요약 — 정본은 아래 "LZ4c 구현 규칙"): 인자를 푼 결과의 마지막 글자(숫자 인자는 값)를 본다. 닫는 괄호·따옴표·공백·보이지 않는 글자는 건너뛴다.
  - 한글 음절: 받침이 있으면 앞 형태(을, 이, 은, 과, 으로, 아, 이랑, 이나, 이며, 이여), 없으면 뒤 형태. `으로/로`는 받침이 ㄹ이면 `로`.
  - 숫자: 한국어로 읽은 소리로 본다(끝 숫자 0(영)·1(일)·3(삼)·6(육)·7(칠)·8(팔)은 받침 있음, 2·4·5·9는 없음, `으로/로`는 1·7·8(ㄹ)이 `로` — 끝 0은 십·백·천·만·억·조… 단위로 읽는다).
  - 그 밖(라틴 문자, 기호, 빈 값): 두 형태를 함께 쓴다(`을(를)`, `(으)로`). 틀린 조사를 고르지 않기 위해서다.
- `josa`는 언어와 무관하게 동작하지만 한국어 번역문에서만 쓰는 것을 권한다. `ko`가 아닌 번역문의 `josa`는 경고다(7.9절).

**LZ4c 구현 규칙**(2026-12-16):

- **보는 값.** josa 자리는 그 인자 값만 본다(바로 앞 출력이 아니다 — `{Name, josa, 을}`만 따로 써도 같다). Text 인자는 지금 문맥으로 푼 결과(그 자리에 `{Name}`으로 넣을 때와 같은 결과 — pseudo 문맥이면 pseudo 결과)의 끝 글자를, Number 인자는 보이는 값(`FormatNumber`와 같은 반올림)을 한국어로 읽은 끝 소리를 본다. Text 인자는 같은 pattern에서 이미 `{Name}`으로 넣었으면 그 결과의 끝소리를 기억해 쓰고(인자마다 — 다시 풀지 않아 중첩 Format에서도 작업량이 선형이다), 아니면 판정하려고 한 번 더 푼다(작업량·깊이·출력 한도는 넣을 때와 같은 규칙). 판정용 풀이는 진단(누락·낡음·확정 전·틀린 번역·빠진 인자)에 세지 않고 관찰자(8.7절)에 알리지 않는다 — 같은 값을 `{Name}` 자리에 넣을 때 한 번 센다. 빠진 인자는 지금처럼 자리 원문을 내고 `missingArguments`에 센다.
- **숫자 읽기.** 소리는 셋이다 — 받침 있음, ㄹ 받침, 받침 없음.
  - 낱 숫자: 0 영·3 삼·6 육은 받침 있음, 1 일·7 칠·8 팔은 ㄹ, 2 이·4 사·5 오·9 구는 없음.
  - Number 인자에 보이는 소수 자리가 있으면 마지막 소수 자리 숫자 하나다(소수는 한 자리씩 읽는다 — 1.5는 오, 소수 최소 자리로 보인 1.50은 영).
  - 정수면 정수를 한국어로 읽은 끝이다. 끝자리가 0이 아니면 그 숫자다. 0이면 끝 0의 수 z로 정한다: z가 1·2·3이면 십·백·천(받침 있음), 4 이상이면 4자리 단위 z/4번째 — 만·억·조·경·해·자·양·구·간·정·재·극(조·해·자·구·재는 받침 없음, 나머지는 있음, ㄹ은 없다). 0 하나뿐이면 영이다. 그래서 10000은 만(을), 10¹²은 조(를)다.
  - 극(10⁴⁸) 위 단위, NaN·무한대는 "그 밖"(두 형태)이다. 부호는 보지 않는다(-3은 마이너스 삼). 숫자 체계와 무관하다(값으로 읽는다).
- **Text의 끝 글자.** 뒤에서부터 다음 글자를 건너뛴다: 공백(General_Category Zs·Zl·Zp, U+0009–U+000D, U+0085), 닫는 괄호(Pe), 닫는 따옴표(Pf), 곧은 따옴표(`"`·`'`·U+FF02·U+FF07), 보이지 않는 글자(Default_Ignorable — 방향 표시 등). 처음 만난 다른 글자로 고른다:
  - 한글 음절(U+AC00–U+D7A3): 종성 번호 (cp − U+AC00) mod 28이 0이면 없음, 8이면 ㄹ, 나머지는 있음.
  - 첫가끝 조합형(NFD — macOS 파일 이름 등): 현대 중성 U+1161–U+1175는 없음, 현대 종성 U+11A8–U+11C2는 있음(U+11AF는 ㄹ). 옛 자모는 그 밖이다.
  - 숫자(ASCII 0–9·전각 U+FF10–U+FF19): 끝에서 이어진 숫자 글자 묶음을 위 정수 읽기로 본다(Text로 넘긴 "1000000000000"은 조). 숫자 사이의 묶음 기호 후보(`,`·`.`·`'`·U+2019·NBSP U+00A0·NNBSP U+202F — CLDR 묶음 기호)는 넘어 읽는다: 맨 오른쪽 묶음이 꼭 세 자리이고, 그 왼쪽 묶음이 모두 세 자리 이하(인도식 두 자리 포함)이며, 기호가 모두 같을 때만 묶음 기호다("1,000,000,000,000"·"1.000.000.000.000"·"1 000 000 000 000"은 조, "10,00,000"은 만). 아니면 맨 오른쪽 기호는 소수점이고 소수는 한 자리씩 읽으므로 끝 숫자 하나다("12,50"·"3.10000000000000"·"1,000.000"·"1000000000.000"은 영). 묶음 기호 하나에 세 자리 묶음 하나("1.000")는 소수점이든 묶음 기호든 소리가 같다(천·영 모두 받침 있음).
  - 그 밖(라틴 문자, 한자, 기호, 건너뛰고 남은 글자가 없음): 두 형태.
- **고르기.** 받침 있음은 앞 형태, 없음은 뒤 형태, ㄹ은 쌍이 `으로/로`면 뒤 형태(`로`)이고 다른 쌍이면 앞 형태다. 쌍 표 `TextJosaPairs`가 쌍마다 `rieulTakesVowel`을 가진다. 두 형태 표기는 LZ1c 그대로다.
- **UE 비교.** UE `|hpp`(`TextFormatArgumentModifier.cpp` 476–511행)는 값을 넣고 끝 글자가 한글 음절·ASCII 숫자일 때만 조사를 붙인다(그 밖은 조사를 빼먹는다). 닫는 글자를 건너뛰지 않고(`"가방"` 뒤 조사 없음), 숫자는 모두 받침 있음으로 본다(`(LastArgChar - 0xAC00) % 28`이 숫자에서 음수 나머지라 늘 참 — "2을", 1조도 을) — `(으)로`만 1·7·8이 `로`다. 조합형 한글은 그 밖이다. Rocks는 그 밖에 두 형태를 쓰고, 닫는 글자를 건너뛰고, 숫자 값을 한국어로 읽고, 조합형을 읽는다.

### 5.5 언어 규칙: CLDR 생성 표

- 복수 범주(기수·서수), 숫자 기호(소수점·묶음 기호·묶음 크기·숫자 체계), 언어 태그의 정규화와 부모 사슬(8.2절)은 **CLDR 데이터에서 생성한 표**로 Localization 안에 둔다(LD12).
- 이유: vendored ICU는 `source/common`만 가져왔고 복수 규칙(`plurrule`)·숫자 서식(`number_*`)이 있는 i18n 라이브러리가 없다(`ThirdParty/Icu/ThirdParty.json` notes). i18n을 들이면 RTTI 예외 범위와 모바일 바이너리 크기가 커지고, IcuData는 TextLayoutBackend가 프로세스 전역으로 등록해 두 번째 등록자와 부딪친다. 필요한 것은 규칙 표 몇 개뿐이다.
- 데이터는 `Core/Source/ThirdParty/CldrData`(cldr-json release zip에서 쓰는 파일만 byte 그대로, ThirdParty.json에 판·해시·라이선스 Unicode-3.0, `embeddedIn` Localization)로 vendoring한다. 판은 vendored ICU(79.1)와 같은 CLDR 49다. LZ3b는 `cldr-core/supplemental`의 `likelySubtags.json`·`parentLocales.json`·`aliases.json`을, LZ4는 `plurals.json`·`ordinals.json`·언어별 `numbers.json`을 더한다.
- C# 생성기(`Rocks.Tooling.Checks` `CldrTables`)가 `Core/Source/Runtime/Localization/Private/CldrTables.generated.h`를 만들어 저장소에 둔다(Unicode 표와 같은 방식 — 빌드 때 만들지 않는다). `Rocks.ToolTests cldr-tables --root . --write`로 다시 만들고, 정책 검사 `cldr-tables`가 저장소 파일이 원본으로 만든 결과와 byte 단위로 같은지 본다. 원본 해시가 manifest와 다르면 만들지 않는다. 복수 규칙은 언어별 조건식을 C++ 함수로(피연산자 n·i·v·w·f·t·e — CLDR 규칙 문법, LZ4), 언어 태그 표(LZ3b)와 숫자 기호는 정렬된 표로. 생성은 결정적이다.
- 언어 태그 표(LZ3b)는 태그를 32-bit 하나로 묶는다: 언어(2–3 글자, 글자마다 5 bit) 15 bit, 문자 체계 번호 8 bit, 지역 번호 9 bit(번호는 생성 표의 정렬된 코드 목록 위치 + 1, 0은 없음). CLDR 49에서 likely subtags 7,868개·parentLocales 198개·한 subtag 언어 별칭 437개·대체가 하나인 지역 별칭 317개(ISO alpha-3 키는 BCP 47 지역 문법이 아니라 뺀다)이고, 문자 체계 182개·지역 296개다. 표 크기는 항목마다 8 byte(약 70 KB)다. likely 값의 언어가 und인 항목(`und-Cpmn` → `und-Cpmn-CY`)도 그대로 둔다. LZ15가 글자 그대로의 작은 표를 더했다: 문법 밖 앞부분 23개, 여러 subtag 규칙 38개, 문자 체계 별칭 1개, 변이형 별칭 2개, 대체가 여럿인 지역 18개(8.2절). 별칭의 대체가 다시 별칭이거나 규칙이 다시 규칙을 부를 수 있으면 생성기가 실패한다(C++는 한 번씩만 바꾼다). 생성기는 언어가 3 글자를 넘거나, 문자 체계 255개·지역 511개를 넘거나, parentLocales에 고리가 있거나, 원본 해시·CLDR 판이 manifest와 다르면 실패한다.
- 그래서 서버·도구·Sandbox 모두 같은 규칙으로 돈다(LR12).
- LZ1–LZ3 동안(생성 표 전)은 영어 규칙만 손으로 쓴 임시 구현이다: 기수 one = 정수 1, 서수 one(n%10=1, n%100≠11)·two(n%10=2, n%100≠12)·few(n%10=3, n%100≠13)·other, 숫자는 `,` 묶음 3자리와 `.` 소수점. 다른 언어로 `SetCulture`하면 `Unsupported`다. LZ4가 이것을 생성 표로 바꾼다.
- 넣는 언어 범위는 CLDR "modern" 범위 전부다(규칙 표는 작다 — 크기는 LZ4에서 재서 기록).
- 대소문자 변환(5.10절)·정렬 비교(5.11절)는 이 표로 하지 않는다. 날짜·시각은 5.7절의 따로 생성한 표다.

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

**LZ4a 구현 규칙**(`Localization/CultureRules.h` — 위 코드에서 바뀐 점 포함):

- **데이터 범위**: `cldr-core/supplemental`의 `plurals.json`·`ordinals.json`·`numberingSystems.json`(모든 언어가 파일 하나씩이라 전부), `cldr-core`의 `coverageLevels.json`·`availableLocales.json`(범위를 정하는 근거 — 생성기가 이것으로 고른다), `cldr-numbers-full/main/<locale>/numbers.json` 가운데 coverage가 `modern`인 언어(CLDR 49에서 100 항목, 언어 95개)의 `availableLocales.full` locale 전부와 `und`(root) — 428개, 약 4.1 MB, 그리고 `cldr-numbers-full/LICENSE`. 생성기는 고른 locale의 파일이 manifest에 모두 있고 남는 파일이 없는지 본다.
- **표 키**: locale 표의 키는 CLDR id의 비교형(`CultureMatchForm` — `pt` → `pt-Latn`, `pt-PT` → `pt-Latn-PT`, `sr` → `sr-Cyrl`, `ca-ES-valencia` → `ca-Latn-ES-valencia`)의 정규화 표기이고 byte 순으로 정렬한다. 부모 사슬(`BuildCultureChain`)의 단계가 비교형이므로 단계마다 이진 탐색 한 번이다. 비교형이 같은 id 둘(`sr`·`sr-Cyrl`)은 내용이 같으면 하나로 두고, 다르면 생성 실패다. 생성기의 비교형 계산은 런타임 `CultureMatchForm`과 같은 likely subtags 표를 쓴다. 생성기는 시험 전용 표(`Localization/Tests/CldrRuleExamples.generated.h`)에 (CLDR id, 키) 쌍 전부를 내고, 시험이 `CultureMatchForm(Parse(id)) == 키`를 전수 확인한다(키가 고정점인지만 보면 생성기와 런타임이 다른 문자 체계를 골라도 통과하므로).
- **복수 규칙 문법**: UTS #35 plural rules 가운데 CLDR 49가 쓰는 것만 받는다 — `or`·`and`, `=`·`!=`, 범위 `a..b`, 목록 `,`, `%`, 피연산자 n·i·v·w·f·t·e·c. 옛 말(`is`·`in`·`within`·`not`)이나 다른 낱말이 나오면 생성 실패다. 규칙 뒤 `@integer`·`@decimal` 예시는 두 번 쓴다: 생성기 자체 검사(C# 평가기 — 예시 값마다 그 범주인지, e·c가 0인 예시만), 그리고 시험 전용 표에 규칙 묶음마다 대표 키 하나(숫자 profile도 있는 키 — 없으면 그 묶음은 C# 검사만, 수를 헤더에 적는다)의 예시(범위는 양 끝)를 내어 C++ 시험이 생성한 C++ 함수와 피연산자 계산을 같은 예시로 확인한다(소수 자리는 예시 표기 그대로 min = max). 내용이 같은 규칙 묶음은 함수 하나다(CLDR 49 기수 39·서수 28). 판정 순서는 zero·one·two·few·many이고 맞는 것이 없으면 other다.
- **피연산자**: Rocks는 지수·compact 표기를 쓰지 않으므로 e = c = 0이다. n은 절댓값이다. n의 같음·범위 비교는 n이 정수일 때만 맞는다(f ≠ 0이면 `=`는 거짓, `!=`는 참 — UTS #35의 범위는 정수만 뜻한다). i는 정수부다. 정수부가 uint64를 넘으면 i는 포화값(규칙의 어떤 상수와도 같지 않다)이고 나머지(`%`)는 정수부 끝 18자리로 계산한다(규칙의 나눗수는 모두 10^6 이하라 결과가 같다 — 생성기가 나눗수가 10^18의 약수인지 본다). v·f는 표시되는 소수 자리(최소 자리로 채운 0 포함), w·t는 끝 0을 뗀 것이다.
- **언어 찾기** `CultureRules::Find(const CultureTag&)`(위 코드의 `StringView` 대신 정규화된 태그): 숫자 profile은 `BuildCultureChain`의 단계 순서로 찾는다(main 데이터 상속 — parentLocales 포함). 기수·서수 묶음은 parentLocales를 쓰지 않고 subtag 떼기로 찾는다: 확장형(L-S-R-변이형)에서 끝 subtag를 하나씩 떼어 L-S까지, 마지막으로 언어만의 비교형(`CultureMatchForm(L)`). ICU `PluralRules`(`plurrule.cpp` — `ulocimp_getParent`로 subtag를 뗀다, UE 5.8이 쓰는 것)와 같고, CLDR 49 `parentLocales.json`의 복수 규칙 목록(`plurals`)도 비어 있다. 그래서 `hi-Latn`·`az-Cyrl`·`pa-Arab`은 언어 규칙(hi·az·pa)을, `pt-AO`는 pt 규칙(0 → one)을 받는다(pt-PT 규칙이 아니다). 찾지 못하면 root(`other`만 — CLDR 데이터에 규칙이 없는 `qu`의 기수, `ak`·`nn` 등의 서수가 그렇다. CLDR·ICU와 같다). 숫자 profile이 사슬에 없으면 NotFound다(그 언어는 넣은 범위 밖 — 쓰는 쪽이 `FindWithRootNumbers`(root 숫자·그 언어 복수 규칙)를 쓰고 알린다, LZ4b). 사슬 오류(빈 태그 InvalidArgument, 표에 없는 언어 Unsupported, CapacityExceeded)는 그대로 돌려준다. pseudo 태그(`IsPseudoCulture`)는 InvalidArgument다(pseudo는 해석 때 바꾸는 것이라 규칙이 없다 — 쓰는 쪽이 원문 언어 규칙을 쓴다, LZ4b).
- `CultureRules::Root()`는 CLDR root(`und`)다: latn 숫자, 소수점 `.`, 묶음 `,`, 음수 `-`, 묶음 크기 3·3, 최소 묶음 1, 기수·서수 모두 `other`만. `CultureRules`는 생성 표를 가리키는 색인 셋이라 할당하지 않고 복사가 싸며 여러 스레드에서 같이 써도 된다. 기본 생성은 없다(값은 `Find`·`Root`로만).
- **숫자 profile**: locale의 `defaultNumberingSystem`(ar는 arab, ar-MA는 latn 등 CLDR 그대로 — ICU 기본, 그래서 UE와 같다)의 숫자 열(`numberingSystems.json` — `numeric`이고 연속한 10 코드 포인트가 아니면 생성 실패), 그 체계 `symbols`의 `decimal`·`group`·`minusSign`·`nan`·`infinity`(byte 그대로 — 방향 표지 LRM·ALM 포함), `decimalFormats` standard 패턴의 묶음 크기(primary·secondary — `#,##0.###`는 3·3, `#,##,##0.###`는 3·2), `minimumGroupingDigits`(1·2). 패턴에 `;`·앞뒤 글자·`.###` 아닌 소수부가 있거나, 그 체계의 `symbols`·`decimalFormats`가 없으면 생성 실패다. 같은 profile은 하나로 둔다.
- **숫자 쓰기** `FormatNumber(value, grouping, out)`(out에 덧붙인다): 정수는 그대로, 실수는 `maxFractionDigits` 자리 고정 소수점으로 반올림한다(이진 값의 정확한 십진 반올림 — 지금 임시 규칙과 같다. ICU는 가장 짧은 십진 표기에 half-even이라 `0.0005` 같은 경계값에서 다를 수 있다 — 기록만). 끝 0은 `minFractionDigits`까지 뗀다. NaN은 `nan` 기호, 무한대는 (음수면 `minusSign`) + `infinity` 기호다. 음수(반올림해 0이 된 음수 포함 — 5.6절 `-0`)는 `minusSign`을 앞에 붙인다. 묶음은 grouping이고 정수부 자리 수가 primary + minimumGroupingDigits 이상일 때만 넣는다(es `1234`·`12.345`). 숫자는 profile 숫자 열로 바꾼다(ar `١٬٢٣٤٫٥`).
- **`TextNumber`**: 위 코드와 같다. `minFractionDigits` ≤ `maxFractionDigits` ≤ `MaxTextNumberFractionDigits`(15)를 어기면 계약 위반(Fatal)이다. 복수 판정(`Cardinal`·`Ordinal`)은 `FormatNumber`와 같은 반올림 결과로 피연산자를 정한다(보이는 값으로 고른다 — 5.6절 "LZ1c 해석 규칙"과 같다).
- **범주 목록** `CardinalCategories()`·`OrdinalCategories()`: 그 묶음에 있는 범주를 Zero → Other 순으로(other는 늘 있다). LZ4d 번역문 검사가 쓴다. `PluralCategory`·`PluralCategoryName`은 이 헤더로 옮겨 공개한다(지금은 `TextResolve.cpp` 안).
- **크기**(LZ4a 측정, 64-bit): 기수 규칙 묶음 39개(키 219 — likely subtags에 없는 언어 2개는 런타임 사슬이 닿지 않아 넣지 않는다)·서수 28개(키 106), 규칙 함수 67개, 숫자 profile 43개(키 417 — locale 427개 가운데 비교형이 같고 내용도 같은 10개를 합침). 자료는 키 표 셋 약 18.9 KB(항목 16 byte + 키 글자)와 profile 약 4 KB로 모두 약 23 KB다. 생성 헤더는 약 2,040줄, vendoring한 원본은 numbers.json 428개 약 4.1 MB다(4,075,431 byte — 저장소에만 있고 바이너리에 들지 않는다).
- **UE 비교**: UE 5.8은 ICU i18n(`FCulture`의 `FDecimalNumberFormattingRules`·`ICUPluralRules` — `ICUCulture.cpp`)으로 같은 CLDR 데이터를 쓴다. Rocks는 i18n 없이 같은 데이터에서 만든 표를 쓴다(LD12 — 위 이유). 다른 점: 최소 묶음은 UE가 `DecimalFormat::getMinimumGroupingDigits()`(속성 기본값이라 1 — es만 CVar로 2)를 쓰고 Rocks는 CLDR 값(pl·pt-PT 등 2 — `1234`)을 쓴다(ICU NumberFormatter 기본과 같다 — 개선). es는 UE가 기본으로 RAE 표기(`ICUCulture.cpp` — 묶음 NBSP)를 쓰고 Rocks는 CLDR 그대로(`12.345`)다(차이 기록 — 바꾸려면 CLDR 밖 규칙이라 결정이 필요하다, 11.3절 후속 없음). UE는 기호를 UTF-16 한 글자로 줄이고 Rocks는 byte 그대로 쓴다(방향 표지가 든 기호 — 개선). UE의 실수 복수형은 `select(double)`이라 보이는 값이 아니라 값으로 고르고, Rocks는 보이는 값으로 고른다(개선). 복수 규칙 찾기(subtag 떼기)는 ICU·UE와 같다.

### 5.6 해석

```cpp
// 해석에 쓸 상태 한 묶음이다(8.3절 TextService가 만든다). 불변 데이터의 공유 핸들이라 복사가
// 싸고(참조 계수) 여러 스레드에서 같이 읽어도 된다.
class TextContextSnapshot {
public:
    Span<const CatalogSnapshot> Chain() const noexcept;  // 언어 사슬 순서의 catalog(8.2절)
    CultureRules Rules() const noexcept;                 // LZ4b — 값(색인 셋)
    bool UsesRootNumbers() const noexcept;               // LZ4b — 숫자가 root 표기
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
  - `Rules()`(`CultureRules`)는 LZ4b에서 더했다(아래 "LZ4b 구현 규칙"). 그 전까지 숫자·복수형은 임시 영어 규칙이었다.
  - **사슬 조회**: 문구마다 사슬 앞에서부터 보며 같은 TextId이고 sourceRevision이 맞는 첫 번역을 쓴다. 맞는 번역이 없으면 원문이다. 어느 단계에 같은 TextId가 있었으면 stale, 없었으면 missing을 하나 센다. **빈 사슬(원문 언어)은 찾지 않고 세지 않는다**(원문이 정상 표시다 — 전에는 무효 catalog가 missing을 셌다). catalog 조회 작업량은 단계마다 이진 탐색 한 번이 1이다(빈 catalog 단계는 찾지 않아 0 — LZ3a, 7.6절).
  - (언어, TextId)마다 한 번 남기는 로그(8.7절)는 TextService와 함께 LZ3에서 한다. 그때 낡음·없음이 난 사슬 단계도 진단에 싣는다(전의 `ResolveLocalizedText` Warning은 LZ2c2에서 함께 지웠다. LZ2c2부터 LZ3까지는 번역이 낡거나 없어 원문으로 떨어져도 로그가 없다 — 이 기간에는 번역 catalog를 싣지 않으므로 드러나는 일이 없다).
- Format 이력은 패턴과 인자 값(Text·숫자)을 그대로 가지고 있으므로, 언어가 바뀌면 같은 이력을 새 catalog·규칙으로 다시 푼다. 복수형·조사도 다시 고른다.
- 진단(`missingTranslations`·`staleTranslations`)은 지금과 같다. 로그는 (언어, TextId)마다 한 번만 남긴다(같은 문구가 매 프레임 Warning을 내지 않게, 8.7절).
- 결과가 `Result`인 것은 해석 한도(`TextResolveLimits` — 깊이·작업량) 초과 때문이다. 할당 실패는 Fatal이다(4.8절).
- 작업량 단위: catalog 조회는 이진 탐색 한 번이 1이다(LZ3a 전에는 항목마다 1이었다 — 7.6절).
- **LZ1c 해석 규칙**:
  - Localized(코드·에셋 문구)와 그 번역은 인자가 없어도 서식으로 읽는다. Invariant·`FromValue`·`Text::Integer`는 글자 그대로다(노드의 패턴 표지 `patternSyntax` — Localized만 참, 메타데이터 문구의 글자 그대로 Localized는 LZ5).
  - 숫자 인자(`Format`에 넘긴 정수·실수)는 `Number` 이력이고 문맥 언어 규칙(`Rules().FormatNumber` — LZ4b부터, 그 전은 임시 영어 규칙)으로 쓴다: 실수는 소수 3자리까지 반올림 후 끝 0을 뗀다. `{N}`·`{N, number}`는 묶음, `::group-off`는 묶음 없음. `Text::Integer`는 ASCII 고정 표기 그대로다(인자로 넘겨도).
  - 복수 범주와 `=N`은 표시되는 값(CLDR 피연산자 i·v)으로 고른다: 1.0은 `1`(one), 1.5는 other, 0.9996은 `1`(one), 절댓값으로 본다(-1도 one). `=N`이 범주보다 먼저다. 반올림해 0이 된 음수(-0.0, -0.0001)는 `-0`으로 보이고(ICU 기본 부호 표시와 같다) `=0`에 맞는다.
  - `select`는 인자 Text를 지금 언어로 푼 문자열과 selector를 비교한다(없으면 `other`).
  - 값이 없는 인자 자리(인자 없이 쓴 서식 문구 등)는 그 자리 원문(`{Name}`)을 그대로 두고 진단 `missingArguments`를 센다.
  - 번역의 문법이 틀리면 원문으로 대신하고 `invalidTranslations`를 센다. 데이터 원문까지 틀리면 원문 글자 그대로다. 문법은 출력 전에 검사하므로(`RenderTextPattern`) 틀린 번역이 남긴 출력·진단은 없다.
  - 출력은 case를 배열로 모으지 않는다: 선택 인자는 끝까지 읽어 원문 자리를 얻고, 처리기에 고를 기준(같은 `=N` 값·범주 이름·select 값)을 물은 뒤 다시 읽으며 고를 위치만 기억한다(중첩된 Text를 풀며 깊어지는 스택에 case 배열이 쌓이지 않게 — LZ1c 리뷰).
  - 작업량: 서식 원문 byte를 두 번(검사와 출력), 결과 출력 byte를 한 번 센다(Localized "x" 하나 = 노드 1 + catalog 1 + 읽기 2 + 출력 1). 고른 case는 중첩 깊이만큼 더 읽힐 수 있으나 `MaxTextFormatDepth`로 묶인 상수 배다.
- **LZ4b 구현 규칙**(해석 연결):
  - **문맥의 규칙**: `TextContextSnapshot::Create`가 언어 규칙을 한 번 정해 문맥에 싣는다(해석마다 찾지 않는다). `CultureRules::Find(culture)`가 성공하면 그 규칙이다. NotFound(넣은 CLDR modern 범위 밖 — 숫자 profile이 사슬에 없음)면 `CultureRules::FindWithRootNumbers(culture)`다: 숫자는 root 표기이고 기수·서수는 `Find`와 같은 subtag 떼기로 찾은 그 언어 규칙이다(CLDR은 modern 밖 언어에도 복수 규칙을 둔다 — mt 1 one·2 two·3 few·11 many. 복수 규칙까지 버리면 문법이 틀린다). Unsupported(likely subtags 표에 없는 언어 — TextService는 이 언어를 먼저 거부하지만 `Create`를 직접 부르는 쪽을 위해)는 `CultureRules::Root()`다. 두 경우 모두 문맥의 `UsesRootNumbers()`가 참이다. pseudo 언어는 원문 언어(`SourceTextCulture`)의 규칙이다(8.5절 — 숫자·복수형은 바꾸지 않는다, `UsesRootNumbers()` 거짓). `Source()`도 원문 언어 규칙이다(찾지 못하면 Fatal — 넣은 데이터의 계약). 그 밖의 오류(CapacityExceeded 등)는 `Create`의 그 오류다. 원문 언어라도 다른 문자 체계 변형(`en-Dsrt` — 숫자 사슬이 en-Latn에 닿지 않는다)은 숫자가 root 표기이고(root와 en 숫자는 같다) 복수형은 subtag 떼기로 en 규칙이다.
  - **`CultureRules::FindWithRootNumbers(culture)`**(LZ4b에서 더함): 숫자 profile은 root, 기수·서수는 `Find`와 같은 찾기다(찾지 못하면 root). 오류: 빈 태그·pseudo InvalidArgument, likely subtags 표에 없는 언어 Unsupported. `Find`가 NotFound인 언어에 쓴다(숫자 데이터가 있는 언어에 부르면 숫자만 root로 바뀐다 — 쓰는 쪽 선택).
  - **`CultureRules::FindForText(culture, rootNumbers)`**(LZ4d1에서 더함): 위 "문맥의 규칙" 고르기(Find → NotFound면 `FindWithRootNumbers` → Unsupported면 `Root()`)를 한 곳에 둔 공개 함수다. 해석 문맥(pseudo가 아닐 때)과 번역문 복수 범주 검사(7.9절 규칙 13)가 같이 써서 두 쪽이 같은 규칙을 본다. `rootNumbers`는 숫자가 root 표기인지(뒤의 둘)다. 오류: 빈 태그·pseudo InvalidArgument, 그 밖의 Find 오류 그대로(실패하면 `rootNumbers`는 그대로).
  - **공개 API**: `CultureRules Rules() const`(값 — 색인 셋이라 복사가 싸다. 무효 문맥은 `Root()`), `bool UsesRootNumbers() const`(무효 문맥은 거짓).
  - **해석**: 숫자 인자 표기는 `Rules().FormatNumber`, `plural`은 `Cardinal`, `selectordinal`은 `Ordinal`이다(`TextNumber`의 소수 자리는 기본값 — 실수 최소 0·최대 3). `=N`은 범주보다 먼저이고, 보이는 값(같은 반올림 결과)이 음이 아닌 정수(소수부가 모두 0 — `-0` 포함)이고 uint64에 들 때만 맞는다(언어와 무관 — ICU의 `=N`이 n으로 비교하는 것과 같다). 숫자 표기는 결과 String에 붙이기 전에 한 번 임시 String에 쓰고, 그 byte를 출력 byte로 센다(한도는 전과 같다). NaN·무한대 기호는 CLDR 기호다(root·en은 `NaN`·`∞`로 전과 같다).
  - **경고**: TextService는 `SetCulture`로 게시한 문맥이 `UsesRootNumbers()`이면 그 culture 태그를 처음 게시할 때 한 번 Warning을 남긴다(`Culture {Culture} has no CLDR number data; numbers use the CLDR root format` — 같은 서비스에서 같은 태그를 다시 게시·다시 읽기해도 다시 남기지 않는다. 숫자 profile은 지역까지 본 사슬로 정하므로 태그마다다 — `mt`와 `mt-MT`는 각각 한 번). 번역 누락 진단과 따로 두어 원문 언어 변형(`en-Dsrt`)도 알린다.
  - **UE 비교**: UE는 culture마다 ICU 규칙을 쓰고, 실은 ICU 데이터(묶음 — English·EFIGS·All 등)에 없는 culture는 `GetCulture`가 기본 culture로 대신하지 않아(`EAllowDefaultCultureFallback::No` — `ICUInternationalization.cpp`) `FInternationalization::SetCurrentCulture`가 실패하고 앞 culture가 남는다. Rocks는 번역이 있는 언어는 게시하고 숫자만 root 표기로 두며 경고한다(번역·복수형을 막지 않는다 — 조용한 대체가 아니다).

### 5.7 백분율과 날짜·시각

**LZ8 구현 규칙**(2026-12-24). UE `FText::AsPercent`·`AsDate`·`AsTime`·`AsDateTime` 자리다. UE처럼 함수마다 이력 종류를 두지 않고 서식 자리로 쓴다(ICU MessageFormat 문법 — 번역 도구가 읽고, 번역자가 날짜와 시각의 순서와 사이 글자를 고칠 수 있다).

```cpp
constexpr TextLiteral DoneText = Loc("Example.Done", "{Fraction, number, percent}");
constexpr TextLiteral SavedText = Loc("Example.Saved", "{When, date, medium} {When, time, short}");
Text done = DoneText.Format({{"Fraction", 0.25}});            // en "25%", tr "%25", fr "25 %"
Text saved = SavedText.Format({{"When", DateTime::UtcNow()}}); // en "Dec 24, 2026 7:17 PM"(지역 시각)
```

- **백분율** `{N, number, percent}`(LZ8a)
  - 값은 비율이다: 100을 곱해 쓴다(ICU `percent` 스타일·UE `AsPercent`와 같다). ICU의 다른 꼴 `::percent`는 곱하지 않아 헷갈리므로 받지 않는다(`InvalidNumberStyle`).
  - 소수 자리는 0이고 반올림한다(ICU 백분율 패턴·UE 기본). 곱셈은 double이고, 정수 인자는 넘치지 않으면 정수로 곱한다.
  - 표기는 locale의 `percentFormats` standard 패턴이다: 기호 앞뒤 자리와 띄어쓰기(`%#,##0`·`#,##0 %`), 그 숫자 체계의 `percentSign`(방향 표지 포함), 패턴의 묶음 크기(bn은 숫자 3·2와 달리 3·3). 최소 묶음은 숫자와 같다. 음수 부호는 앞 기호보다 앞이다(`-%25`). NaN·무한대에도 기호를 붙인다. 반올림해 0이 된 음수는 `-0%`다(5.6절 `-0`과 같다).
  - API: `CultureRules::FormatPercent(ratio, out)`.
- **날짜·시각 값**(LZ8c): 서식 인자는 `DateTime`과 `TextWallClock`을 받는다.
  - `DateTime`은 UTC다(Core 규칙 — 저장·비교는 UTC). 해석할 때 OS 지역 벽시계로 바꾼다(UE 기본과 같다). 그래서 서버가 보낸 이력도 보는 사람의 지역 시각으로 보인다.
  - `TextWallClock{시각}`은 바꾸지 않고 쓴다(UE `GetInvariantTimeZone` — 이미 지역 시각인 값, 게임 안 달력).
  - 지역 시각으로 바꾸지 못하면(OS 실패·범위 밖) UTC로 쓰고 시각 자리 뒤에 ` UTC`를 붙이며, 프로세스에서 한 번 Warning을 남긴다. 조용히 다른 시각을 보이지 않는다.
  - 다시 풀기: 언어를 바꾸면 다시 쓴다. OS 시간대가 바뀐 것은 알리지 않는다(UE와 같다 — 다음 해석부터 맞다).
- **날짜·시각 자리**: `date`는 `short`·`medium`·`long`·`full`, `time`은 `short`·`medium`이고 스타일이 없으면 `medium`이다(ICU 기본). 그 밖은 `InvalidDateTimeStyle` 오류다. `time`의 `long`·`full`과 skeleton은 5.9절이다.
  - 인자 쓰임 `TextArgumentUse::DateTime`: 날짜·시각 값만 받는다. `number`·`plural`·`select` 자리와 섞으면 `ConflictingArgumentKinds`다. 코드 문구가 다른 값을 넘기면 지금처럼 계약 위반이다(4.6절).
  - 번역·데이터 때문에 종류가 어긋나면 그 값의 `{Name}` 표기를 쓴다(숫자 자리에 온 날짜, 날짜 자리에 온 숫자·Text). `plural`·`select`는 `other`다.
  - ICU의 날짜·시각 합침 패턴(`dateTimeFormats`)은 쓰지 않는다. 합치는 순서와 글자는 문구에 있다.
- **데이터**(LZ8b): `cldr-dates-full/main/<locale>/ca-gregorian.json`(숫자와 같은 428 locale, 8,704,125 byte — 저장소에만 있다)과 `cldr-core/supplemental/dayPeriods.json`. 생성기가 `CldrDates.generated.h`를 만든다(정책 `cldr-tables`).
  - 달력은 언제나 그레고리력이다. ICU·UE는 locale의 기본 달력(th 불기, fa 이란력)을 쓴다 — 다른 달력 데이터가 필요한 곳이 생기면 더한다(차이 기록). th의 `long`·`full`은 CLDR 그대로 기원 이름이 붙는다.
  - 패턴 필드: `y`·`yy`·`M`·`MM`·`MMM`·`MMMM`·`d`·`dd`, 요일(`EEE`·`EEEE`·`cccc` — `full`에만), `G`, `H`·`HH`·`h`·`hh`, `m`·`mm`, `s`·`ss`, `a`, `B`와 `'` 인용. 그 밖의 필드나 자리는 생성 실패다. 요일 이름은 그 패턴의 필드가 가리키는 목록 하나만 싣는다.
  - `B`(zh-Hant의 "晚上7:17")는 `dayPeriods.json`의 시간대 규칙을 시(0–23)마다의 이름 24칸으로 편다. 정각에만 쓰는 이름(자정·정오)은 쓰지 않는다(ICU는 0시 0분에 "午夜"을 쓴다 — 차이 기록).
  - 숫자는 그 locale의 숫자 체계 숫자다(5.5절 profile). 묶음은 없다.
  - 언어 찾기는 숫자 profile과 같은 부모 사슬이고, 없으면 root(`2026-12-24`·`19:17`)다. `CultureRules`가 색인 하나를 더 가진다.
  - 표기는 CLDR 그대로다. en의 시각과 AM·PM 사이는 좁은 비분리 공백(U+202F)이다.
  - API: `CultureRules::FormatDate(wall, style, out)`·`FormatTime(wall, style, out)`(벽시계 값 — 시간대를 바꾸지 않는다).
- **조사**: josa는 그 인자를 마지막으로 넣은 표기의 끝소리를 본다. 백분율은 "퍼센트"(받침 없음 — `25%를`), 날짜·시각은 쓴 글자의 끝이다. 아직 넣지 않은 날짜·시각은 `{Name}` 표기로 본다. 숫자 표기 뒤는 지금과 같다(5.4절).
- **이력**(4.9절 LZ7 표지에 더함): 9 UTC 시각, 10 벽시계 시각(각 i64 tick). 인자 자리에만 오고, `DateTime` 범위 밖이면 CorruptData다. 옛 빌드는 모르는 표지라 CorruptData로 거부한다.
- **번역 파일과 도구**: `args` 선언에 `"date"`를 더한다(`"number"`·`"text"` 옆). 번역문 검사는 날짜 인자를 숫자·select 자리에 쓴 것과 그 반대를 `ArgumentKind`로 알린다. PO·CSV 내보내기의 인자 설명에도 나온다.
- **Sparks**: 언어에 날짜·시각 값 타입이 없어 `date`·`time` 자리가 있는 `Loc`은 인자를 채울 수 없다(컴파일 오류 S0431과 실행 쪽 검사). 백분율은 숫자라 그대로 쓴다.
- **쓰는 곳**(LZ8d): 진행 창과 오디오 인스펙터의 백분율(원문의 `%` 글자를 없앤다), 최근 프로젝트와 자동 저장 복원 창의 시각(셸 문구 `Shell.TimeFormat` 하나 — `MakeShellTimeText`, 숫자를 직접 이어 붙이던 코드를 지운다). 진행 창은 끝나기 전에 100%가 보이지 않게 정수 백분율로 내린 비율을 넘긴다(UE와 같다).
- 통화와 기간은 5.8절, 시간대와 날짜 skeleton은 5.9절이다.

### 5.8 기간과 통화

**LZ9 구현 규칙**(2026-12-26 — 사용자가 후속 기능을 순서대로 하기로 함). UE `FText::AsTimespan`·`AsCurrency`·`AsCurrencyBase` 자리다. LZ8처럼 함수가 아니라 서식 자리로 쓴다.

```cpp
constexpr TextLiteral TookText = Loc("Example.Took", "Took {Elapsed, duration}");
constexpr TextLiteral PriceText = Loc("Example.Price", "{Price, number, currency}");
Text took = TookText.Format({{"Elapsed", TimeSpan::FromTicks(ticks)}});     // en "Took 1:02:03", da "1.02.03"
auto price = TextCurrency::TryFromMinorUnits(1099, 2, "USD");               // 10.99달러
Text label = PriceText.Format({{"Price", price.Value()}});                  // en "$10.99", de "10,99 $"
```

- **기간** `{N, duration}`(LZ9a): 값은 `TimeSpan`이다.
  - 꼴은 UE `AsTimespan`과 같다: 한 시간 이상이면 `시:분:초`, 아니면 `분:초`다. 맨 앞 칸은 0을 채우지 않고 나머지는 두 자리다(`0:05`, `1:02:03`). 시는 하루를 넘어도 계속 세고 묶음 기호를 쓴다(`1,234:05:06`). 초 아래는 버린다.
  - 음수는 그 언어의 음수 부호를 앞에 붙인다(`-1:30`). 초 아래를 버려 0이 되면 부호가 없다(`0:00`). UE는 음수 기간의 칸마다 부호가 붙어 읽을 수 없는 꼴이 된다(차이 기록).
  - 칸 사이는 CLDR `timeSeparator`(da·fi `.`)이고 숫자는 그 언어의 숫자다. UE는 `:` 문구를 번역하게 둔다(차이 기록). CLDR의 `durationUnit` 패턴(af·be·lt가 맨 앞 칸도 두 자리)은 쓰지 않는다 — 그 데이터(units.json 69 MB)를 들일 만한 차이가 아니다.
  - ICU의 `duration`은 초 숫자를 받는다. Rocks는 숫자를 받지 않는다(단위를 잘못 넘기는 일을 막는다).
  - 스타일이 없다. `{N, duration, short}`는 `InvalidArgumentSyntax`다.
- **금액 값** `TextCurrency`(LZ9b): 통화 코드는 값이 가진다. 번역이나 언어가 통화를 바꾸지 않는다. UE는 코드를 비우면 그 언어의 통화를 쓴다 — 같은 10이 언어를 바꾸면 10달러에서 10원이 되므로 받지 않는다(차이 기록).
  - `TryFromAmount(금액, 코드)`는 실수 금액이고, `TryFromMinorUnits(단위 수, 단위 자릿수, 코드)`는 가장 작은 단위의 정수(센트)다. 뒤의 것은 끝까지 정수로 계산해 오차가 없다. 단위 자릿수를 부르는 쪽이 주는 까닭: 상점 API의 단위(ISO 4217)와 CLDR의 표시 자릿수가 다른 통화가 있다(IQD는 ISO 3, CLDR 0).
  - 코드는 ISO 4217 꼴(ASCII 대문자 셋)이다. 아니면 `InvalidArgument`다. 표에 없는 코드는 오류가 아니다(코드 그대로, 소수 두 자리 — ICU와 같다).
- **통화 표기** `{N, number, currency}`
  - 소수 자리는 통화가 정한다(CLDR `currencyData` — JPY·KRW 0, KWD 3, 그 밖 2). 남는 자리는 가장 가까운 짝수로 반올림하고(ICU 기본), 모자라면 0을 채운다.
  - 기호는 그 언어의 `symbol`이다(en-US `$`, en-CA `US$`). 자리·부호 자리는 `currencyFormats` standard 패턴이다(음수 패턴이 없으면 앞에 부호). 기호의 숫자 쪽 끝이 글자면 사이에 비분리 공백을 넣는다(`CHF 10.00` — CLDR `currencySpacing`). CLDR의 `alphaNextToNumber` 패턴은 쓰지 않는다: 428 locale 가운데 셋만 이 규칙과 다르고(en-IN·hi-Latn은 묶음이 3·3, uz-Arab은 기호 자리) 그 차이는 받아들인다.
  - 통화 전용 소수점·묶음 기호(`currencyDecimal`·`currencyGroup` — de-AT, fr-CH)를 쓴다. 한 통화만의 패턴·소수점·묶음도 쓴다(en-150의 유로는 다른 통화와 달리 `€10.00`이고, pt-CV의 CVE는 소수점이 `$`다).
  - API: `CultureRules::FormatCurrency(amount, out)`·`FormatDuration(span, out)`.
- **데이터**: `cldr-numbers-full/main/<locale>/currencies.json`(숫자와 같은 428 locale)과 `cldr-core/supplemental/currencyData.json`. 생성기가 `CldrCurrencies.generated.h`를 만든다(정책 `cldr-tables`). 기호가 코드와 같고 자기 표기도 없는 통화는 싣지 않는다. `CultureRules`가 색인 하나를 더 가진다.
- **인자 쓰임**: `TextArgumentUse::Duration`·`Currency`다. 다른 자리와 섞으면 `ConflictingArgumentKinds`이고, 어긋난 번역의 처리와 josa(쓴 글자의 끝)는 날짜와 같다(5.7절). 금액은 `plural`에 쓰지 않는다 — 개수가 아니다.
- **이력**(4.9절): 11 기간(i64 tick), 12 실수 금액(코드 3 byte, f64), 13 단위 금액(코드 3 byte, 단위 자릿수 u8, i64). 인자 자리에만 온다. 코드 꼴이나 자릿수가 범위 밖이면 CorruptData다.
- **번역 파일과 도구**: `args` 선언에 `"duration"`과 `"currency"`를 더한다.
- **Sparks**: 두 값의 타입이 언어에 없어 S0431로 거부한다(날짜와 같다).
- **쓰는 곳**: 조명 빌드 알림의 걸린 시간(`Shell.Lighting.Time` — 손으로 이어 붙이던 코드를 지운다). 통화는 아직 쓰는 곳이 없다.

### 5.9 시간대와 날짜 skeleton

**LZ9c·LZ9d 구현 규칙**(2026-12-26). UE `AsTime`·`AsDateTime`의 `Long`·`Full` 시각 스타일과, `AsDateTime(DateTime, CustomPattern)`이 하던 "필요한 칸만 보이기"의 자리다.

```cpp
constexpr TextLiteral StartText = Loc("Example.Start", "{When, date, ::MMMEd} {When, time, long}");
constexpr TextLiteral DayText = Loc("Example.Day", "{When, date, ::EEEE}");
Text start = StartText.Format({{"When", startsAt}});  // en "Thu, Dec 24 7:17:05 PM GMT+9"
```

- **시간대 표시**(LZ9c): `time, long`은 짧은 꼴(`GMT+9`, `GMT+5:30`), `time, full`은 긴 꼴(`GMT+09:00`)이다.
  - 패턴은 CLDR `timeFormats`의 `long`·`full`이다. 시간대 필드 `z`·`zzzz`를 지역화한 GMT 표기(UTS #35 `O`·`OOOO`)로 쓴다: `gmtFormat`과 `hourFormat`(부호·구분자)과 그 언어의 숫자를 쓰고, 시는 짧은 꼴이 한 자리·긴 꼴이 두 자리, 짧은 꼴은 분이 0이면 뺀다(ICU와 같다). 차이가 0이면 `gmtFormat`에서 자리를 뺀 글자(`GMT`·`UTC`)다. 초 단위 차이(옛 지방시)는 버린다(ICU는 `GMT+08:27:52`처럼 초까지 쓴다 — 차이 기록).
  - **시간대 이름**(`PST`, `Korean Standard Time`)은 넣지 않는다. ICU·UE는 이름이 있으면 이름을 쓴다(차이 기록). 근거: 이름은 언어 묶음 154개·항목 48,651개·글자 1.1MB라(CLDR 49 측정) 모든 게임의 실행 파일이 그만큼 커지고, OS 시간대를 CLDR metazone으로 바꾸는 표(`windowsZones`·`metaZones`)도 따라온다. GMT 표기는 ICU가 이름이 없을 때 쓰는 바로 그 표기라 뜻이 빠지지 않고, 지역마다 뜻이 다른 약자(`CST`)보다 분명하다. 이름이 꼭 필요한 화면이 생기면 다시 정한다.
  - 차이는 그 시각의 것이다(일광 절약 시간 반영 — 지역 벽시계에서 UTC를 뺀다).
  - `TextWallClock`은 시간대가 없는 값이다. `long`·`full`도 `medium`으로 쓴다(없는 시간대를 지어내지 않는다).
  - 지역 시각으로 바꾸지 못하면 UTC 시각에 `GMT` 표기가 붙는다. 이미 시간대가 보이므로 ` UTC`는 더하지 않는다.
- **skeleton**(LZ9d): `{When, date, ::<칸>}`·`{When, time, ::<칸>}`. 칸의 순서와 글자는 언어가 정한다(CLDR `availableFormats`). 직접 쓴 패턴(`dd/MM/yyyy`)은 받지 않는다 — 언어마다 순서가 달라 번역문마다 다시 써야 한다. UE의 `CustomPattern`은 strftime 꼴이라 이 문제가 있다(차이 기록).
  - 받는 이름은 아래 목록뿐이고 글자가 같아야 한다. 나머지는 `InvalidDateTimeStyle`이다. ICU는 아무 조합이나 받아 가까운 것으로 맞추지만(`DateTimePatternGenerator`), Rocks는 모든 언어에 데이터가 있는 것만 받아 결과를 예측할 수 있게 한다.

  | 자리 | 이름 |
  |---|---|
  | `date` | `y` `yM` `yMd` `yMEd` `yMMM` `yMMMd` `yMMMEd` `yMMMM` `yMMMMd` `yMMMMEd` `Md` `MEd` `MMM` `MMMd` `MMMEd` `MMMM` `MMMMd` `MMMMEd` `Ed` `E` `EEEE` |
  | `time` | `h` `hm` `hms` `H` `Hm` `Hms` `ms` |

  - `h`는 12시간, `H`는 24시간이다. 그 언어의 버릇을 따르려면 skeleton이 아니라 `short`·`medium`을 쓴다.
  - 데이터에 없는 것은 ICU처럼 만든다: `EEEE`는 `E`, `MMMM`은 `MMM` 패턴의 글자 이름을 긴 이름으로 바꾼 것이고(숫자 칸은 그대로 — ja `12月`), `yMMMMd`·`yMMMMEd`가 없는 일곱 언어는 `yMMMd`·`yMMMEd`에서 같은 방법으로 만든다.
  - 더 받는 필드: `L`·`LL`·`LLL`·`LLLL`(홀로 쓰는 달 이름), `MMMMM`·`LLLLL`(좁은 이름 — mn), `E`·`ccc`·`cccccc`, `K`(0–11시).
  - 생성기는 패턴이 그 이름의 칸을 꼭 한 번씩 담는지(12시간이면 오전·오후도) 본다. CLDR 49에서 다섯이 어겨 생성기의 `SkeletonFixes` 표로 고친다: gd `yMMM`(주 기준 해 `Y` — 연말에 해가 틀린다)은 `y`로, es-AR `hms`와 fr-CM `h`·`hm`·`hms`(오전·오후 없음 — 7시와 19시가 같은 글자)는 부모 언어의 패턴으로. 원본이 바뀌거나 새로 어기는 언어가 나오면 생성 실패다.
  - 시각 skeleton이 UTC로 물러날 때(위 5.7절) 뒤에 ` UTC`가 붙는다. 날짜는 붙지 않는다.
- **API**: `TextTimeStyle::Long`·`Full`, `CultureRules::FormatTime(wall, utcOffset, style, out)`(시간대를 아는 벽시계), `TextDateTimeSkeleton`과 `CultureRules::FormatSkeleton(wall, skeleton, out)`.
- **데이터**: `cldr-dates-full/main/<locale>/timeZoneNames.json`(428 locale)을 더한다. 쓰는 값은 `hourFormat`·`gmtFormat`뿐이다. 패턴과 이름은 언어끼리 많이 겹치므로 `CldrDates.generated.h`를 글자 표 하나와 번호로 바꾼다(profile마다 포인터를 두지 않는다).
- **이력·인자 쓰임·josa·Sparks**는 날짜와 같다(5.7절). 이력은 값만 저장하므로 바뀌지 않는다.

### 5.10 대소문자 바꾸기

UE `FText::ToUpper`·`ToLower`와 `ETextTransformPolicy`의 자리다. UE처럼 언어마다 다른 규칙을 쓴다(UE는 언어를 바꿀 때 ICU 기본 locale을 화면 언어로 두고 `UnicodeString::toUpper`를 부른다 — `ICUInternationalization.cpp` 529행, `ICUText.cpp` 97행).

**LZ12 구현 규칙**(2026-12-26):

- **결과는 ICU와 같다.** Unicode 전체 대응(`SpecialCasing.txt` — ß→SS, ŉ→ʼN, 낱말 끝 Σ→ς)을 쓰므로 길이가 바뀔 수 있다. 언어 규칙은 넷이다. 나머지 언어는 모두 root다.

  | 규칙 | 언어 | 다른 점 |
  |---|---|---|
  | `Turkic` | `tr`·`az` | i↔İ, ı↔I(`SpecialCasing.txt`의 tr·az 줄) |
  | `Lithuanian` | `lt` | 소문자 i·j·į 위에 다른 부호가 오면 점을 남기고, 대문자로 바꿀 때 그 점을 뺀다(lt 줄) |
  | `Greek` | `el` | 대문자에서 강세를 뺀다(`ά`→`Α`). 갈림표(ϊ)는 남기고, 앞 모음에서 강세를 뺐으면 뒤의 ι·υ에 갈림표를 더한다(`μάιος`→`ΜΑΪΟΣ`). 홀로 선 `ή`(또는)만 강세를 남긴다. 아래 이오타는 뒤의 `Ι`가 된다 |
  | `Armenian` | `hy` | 이음 글자 `և`가 `ԵՎ`다(다른 언어는 `ԵՒ`) |

  - 그리스어·아르메니아어 규칙은 UCD에 없는 CLDR·ICU 규칙이다. 그리스어 글자의 대문자와 부호는 ICU의 표를 옮기지 않고 정규 분해에서 계산한다(대상은 U+0370–03FF·1F00–1FFF·2126의 그리스 문자 체계 글자 — ICU 표와 같은지 전수 대조했다).
  - 제목 표기(titlecase)는 UE `FText`에 없으므로 두지 않는다. 네덜란드어 `IJ`는 제목 표기에만 해당한다.
- **Core**: `Core/Text/CaseMapping.h`의 `TryToUpper`·`TryToLower(input, CaseMappingLanguage, out)`. 언어 태그를 모르고 규칙만 받는다. 데이터와 오류는 `Unicode.h`와 같은 계약이다(CoreDataFoundations 1.6절).
- **CultureRules**: `TryToUpper(text, out)`·`TryToLower(text, out)`. 규칙은 태그의 언어(별칭을 푼 것)로 고르고, 복수형처럼 **화면 언어**의 것이다 — `WithFormatsOf`가 바꾸지 않는다(8.8절). CLDR 숫자 데이터가 없는 언어도 고른다. pseudo 문맥은 원문 언어(root)다.
- **Text**: `Text::ToUpper()`·`ToLower()`는 원본을 자식으로 가진 노드(`TextKind::CaseMap`)를 돌려준다. 언어가 바뀌면 원본을 다시 풀고 그 언어의 규칙으로 바꾼다.
  - 빈 Text와 원문이 빈 Invariant는 그 사본이다. `ToUpper().ToLower()`를 하나로 줄이지 않는다(결과가 다를 수 있다).
  - 원본이 푼 결과 전체에 적용한다. pseudo 문구도 그렇다. 리치 텍스트 태그와 단축키 이름도 바뀌므로 평문에만 쓴다(UE와 같다).
  - 깊이는 한 단계, 작업량은 노드 1 + 원본 결과 byte + 쓴 byte다. 원본 결과와 바꾼 결과가 각각 출력 한도를 지킨다.
  - `Format`의 인자로 쓸 수 있고 pattern으로는 쓸 수 없다(Fatal — 원문 문구가 아니다). `select`의 selector로 쓰면 바꾼 결과로 고른다. `josa`는 바꾼 결과의 끝 글자를 본다.
  - `SourcePattern`·`IsEmpty`·`CollectTextKeyParts`는 원본을 본다. `IsIdentical`은 방향과 원본을 비교한다.
- **저장**(4.9절): 조합 문구다. 이력 표지 14 대문자·15 소문자, 내용은 원본 노드 하나다. 뿌리와 인자 자리에 온다. 원본 자리에는 1–5와 14·15가 온다(숫자 인자 6–13은 Text가 아니다). 원문이 빈 1은 원본이 될 수 없다(CorruptData — 빈 문구는 바꾼 문구가 되지 않는다).
- **TextLabel**: `TextTransformPolicy`가 ASCII 대신 풀 때 쓴 문맥의 규칙으로 바꾼다(9.2b절 LZ2b3의 남은 일). 메뉴 묶음 제목과 컴포넌트 고르기 제목이 이것을 쓴다.
- **쓰지 않는 곳**: 화면에 보일 글자가 아닌 것(파일 이름·식별자 비교)은 지금처럼 `ToUpperAscii`·caseless 키를 쓴다. 언어에 따라 결과가 달라지면 안 된다.
- **Sparks**: 스크립트 `Text`의 `ToUpper()`·`ToLower()`가 이것을 부른다([ScriptRuntime](../ScriptRuntime/19-EI5b.ko.md) 23.15절).

### 5.11 언어별 정렬 비교

UE `FText::CompareTo`·`CompareToCaseIgnored`·`FSortPredicate`의 자리다. UE는 화면 언어의 ICU collator로 비교한다(`ICUText.cpp` 176행). 우리는 CLDR 정렬 데이터에서 생성한 표로 같은 순서를 낸다(ICU i18n 라이브러리와 데이터를 게임에 넣지 않는다).

**LZ13 구현 규칙**(2026-12-26):

- **공개 표면은 `TextCollator` 하나다**(`Localization/TextCollator.h`). `Find(CultureTag)`가 그 언어의 순서를, `Root()`가 언어를 가리지 않는 순서를 준다. 값 복사가 싼 정적 표의 뷰다(할당·수명 없음).
  - `Compare(left, right)`·`Compare(left, right, level)`은 음수·0·양수를 돌려준다. `TryMakeSortKey(text, level, out)`은 byte 순으로 비교하면 같은 순서가 되는 키를 붙인다. 목록이 크면 문구마다 키를 한 번 만들어 정렬한다.
  - 비교할 글자는 부르는 쪽이 그 창의 문맥으로 푼 결과다(`ResolveText`). 비교자가 문구를 풀지 않는다. 비교 한 번마다 두 문구를 다시 푸는 비용과 해석 실패를 정렬 안에 숨기지 않기 위해서다. 그래서 UE처럼 `Text`에 비교 메서드를 두지 않는다.
  - 언어는 화면 언어다(`context.Culture()`). 서식 언어(8.8절)는 순서에 쓰지 않는다. pseudo와 빈 문맥은 `Root()`다. `Find`는 실패하지 않는다 — 규칙이 없는 언어의 순서는 루트 순서가 맞는 답이다.
- **수준**: `Primary`(글자만), `Secondary`(+부호 — UE `CompareToCaseIgnored`), `Tertiary`(+대소문자, 기본 — UE `Default`), `Identical`(+NFD 코드 포인트 순). 화면 목록은 `Identical`로 정렬하면 보이는 글자가 다를 때 순서가 늘 정해진다. `Primary`·`Secondary`에서는 `caseLevel`을 켠 언어(`cu`)도 대소문자를 보지 않는다(ICU는 본다 — 수준의 뜻을 언어마다 다르게 하지 않는다). UE의 네째 수준은 문장 부호를 셋째 수준에서 무시하는 언어(`th`)와 일본어 가나 구분에만 뜻이 있어 두지 않는다(규칙의 `<<<<`는 `=`로 읽는다).
- **순서의 내용**: CLDR 루트 순서(문장 부호 → 기호 → 통화 → 숫자 → 문자 체계)에 언어의 `standard` 규칙(중국어 `zh`는 `pinyin`, `zh-Hant`는 `stroke`)을 얹는다. 규칙이 없는 언어는 루트다. `-u-co-` 확장으로 다른 순서(전화번호부 등)를 고르는 것은 두지 않는다(UE 화면에도 고르는 곳이 없다).
  - 언어 찾기는 자기 태그 → 부모 사슬(정렬 전용 `parentLocales` 포함) → 루트다. `alt="proposed"`인 규칙은 쓰지 않는다(ICU 데이터도 그렇다). 한자는 `alt="short"`(기본 한자 약 2.1만 자)를 쓰고 거기 없는 한자는 코드 순으로 뒤에 온다.
  - 한자의 루트 순서는 UCA의 암시 순서(기본 한자 구역, 그다음 확장 — 코드 순)다. ICU의 기본 데이터는 부수·획 순(unihan)이라 한자 규칙이 없는 언어의 한자 순서가 ICU와 다르다. 그 표(약 10만 자)를 넣을 이유가 없다. 표에 없는 글자는 서하 문자·부품, 여서, 거란 소자, 여진 문자, 전서, 한자, 나머지(배정되지 않은 코드 포인트) 순이다(Unicode 18의 암시 무게).
  - 숫자를 값으로 비교하는 것(`2` < `10`)은 하지 않는다(ICU 기본값·UE와 같다).
- **알고리즘**은 UCA(UTS #10)와 LDML 정렬 규칙(UTS #35 5부)이다. 입력을 NFD로 바꾸고, 가장 긴 축약(떨어진 결합 부호 포함 — 부호는 30개까지 살펴본다(건너뛰는 것은 29개까지). UAX #15 Stream-Safe와 같은 수이고, 부호만 길게 이어진 입력도 길이에 비례하는 시간에 끝난다)과 앞 문맥 규칙을 찾아 정렬 요소로 바꾼 뒤 수준별로 비교한다. 지원하는 설정은 CLDR 규칙에 나오는 것 전부다: `reorder`, `caseFirst`, `caseLevel`, `backwards 2`, `alternate shifted`, `suppressContractions`, `[before 1–3]`, 확장(`/`), 앞 문맥(`|`), 특수 자리, `import`. `normalization`·`optimize`·`strength`는 결과를 바꾸지 않으므로 읽고 버린다(정규화는 늘 한다). 모르는 설정이 있으면 생성기가 멈춘다. 규칙의 공백은 `Pattern_White_Space`다. 아랍어 규칙은 관계 사이에 U+200E를 넣는데, 이것을 글자로 읽으면 규칙이 조용히 듣지 않는다. 여러 정렬 키를 잇는 U+FFFE의 특별한 자리는 두지 않는다(보통 글자다).
- **데이터**: `core.zip`(CLDR 49)의 `allkeys_CLDR.txt`와 `collation/*.xml`을 `Core/Source/ThirdParty/CldrCollation`에 두고 `Rocks.ToolTests cldr-collation --root . --write`가 `CollationTables.generated.h`를 만든다. 생성기가 언어 규칙을 모두 풀어 무게까지 매긴다 — 실행 중에는 규칙을 해석하지 않고 표만 찾는다.
  - 무게: 첫째 수준은 32비트다. 루트 글자의 순위를 위 16비트에 두고, 언어 규칙이 끼워 넣는 글자는 아래 16비트의 빈 자리를 받는다. 둘째·셋째 수준도 루트 순위 사이에 빈 자리를 둔다. 자리가 모자라면 생성기가 멈춘다.
  - 표 크기 상한은 448 KiB다(생성기가 넘으면 멈춘다. 처음 크기는 약 405 KiB이고 대부분이 중국어 두 순서와 한국어 한자다). `TextCollator`를 부르지 않는 실행 파일에서는 링커가 표를 뺀다. 그래서 `TextContextSnapshot`은 collator를 쥐지 않는다.
- **오류**: 비교할 글자는 유효한 UTF-8이어야 한다. `Compare`는 정렬 조건자라 실패를 돌려줄 수 없으므로 잘못된 UTF-8은 Fatal이다(`Text::FromValue`와 같은 계약). `TryMakeSortKey`는 InvalidArgument·OutOfMemory를 돌려주고 out을 되돌린다. 한쪽이 64 MiB를 넘으면 키는 Overflow이고 비교는 Fatal이다. 짧은 글자(정렬 요소 128개까지 — ASCII 128자, 받침 있는 한글 28자쯤)는 할당하지 않는다. 그래서 Core의 정규화기도 32글자까지의 조각을 객체 안에 둔다. 더 길면 문구 allocator를 쓰고, 비교 중 할당 실패는 Fatal이다(4.8절).
- **목록 정렬**(LZ13c, `Localization/TextSort.h`): `SortByShownText(items, context, appendKey)`가 줄마다 키를 한 번 만들어 정렬한다. `appendKey`는 `ShownTextKey`에 문구(`Append(Text)` — 풀어서 언어 순), 이미 글자인 이름(`Append(StringView)`), 식별자(`AppendIdentifier` — byte 순), 수(`AppendNumber`)를 앞선 것부터 붙인다. 키가 같으면 원래 차례를 지킨다. 어디서 실패해도 목록은 그대로다. 비교자에서 문구를 풀면 비교마다 할당하고 실패를 돌려줄 수 없어 이 모양으로 둔다. 창이 없는 코드는 `CurrentTextContext()`(기본 공급자의 문맥, 없으면 원문 문맥)를 쓴다.
- **쓰는 곳**(LZ13c): 화면에 이름순으로 보이는 목록이다 — Inspector의 형·클래스·객체·에셋 고르기, 컴포넌트 더하기, 배치 목록, Director 고르기, Attach 후보, 설정 절, 단축키 표, 에셋 브라우저의 형식 필터와 형식 열(형식마다 순위를 한 번 매긴다). 순서는 목록을 만들 때의 화면 언어로 정한다. 에셋 브라우저와 Outliner의 이름은 언어 순이 아니라 이름 순이다(사용자가 지은 이름이고 수가 많다 — 아래 "이름 순서"). 식별자·경로·파일의 정본 순서, 저장 순서, 해시 입력에는 쓰지 않는다. 언어와 데이터 판에 따라 결과가 바뀌기 때문이다.
- **이름 순서**(LZ19a — UE `UE::ComparisonUtility`): 에셋·폴더·Actor처럼 사용자가 지은 이름은 언어와 무관하게 ASCII 대소문자를 접은 byte 순이되 숫자는 값으로 견준다(`Cube2`가 `Cube10` 앞). Core `Core/Text/NameOrder.h`의 두 함수다. 언어 데이터·할당이 없고 constexpr이다.
  - `CompareNamesByNumberSuffix`(UE `CompareWithNumericSuffix`): 이름 끝의 숫자만 떼어 앞부분, 숫자 순으로 견준다. 숫자가 없는 이름이 앞이다(`Cube` < `Cube0`). 에셋 브라우저의 이름 열·경로 열·폴더 트리(플러그인 뿌리 포함)가 쓴다(UE `FCompareFAssetItemByName`·`FCompareFAssetItemByPath`·`SPathView` 기본 정렬과 같다).
  - `CompareNamesNaturally`(UE `CompareNaturalOrder`): 이름 속 숫자 묶음을 모두 값으로 견주고 `_`는 건너뛴다. 여기까지 같으면 짧은 이름이 앞이다. Outliner의 Item Label 열과 폴더 고르기 목록이 쓴다(UE `SceneOutliner::FNumericStringWrapper`).
  - UE와 다른 점: UE 자연 판은 int64를 넘친 숫자를 -1로 본다. 접미 판은 자릿값을 int32로 곱해 11자리부터 틀릴 수 있고, 20자리부터는 숫자로 보지 않고 이름 전체를 글자로 견준다. 우리는 앞자리 0을 뗀 자릿수와 글자로 견주어 자릿수 한도가 없다.
  - 두 함수 모두 다른 이름에 0을 줄 수 있다(`Cube1`·`Cube01`, `a`·`A`). 쓰는 쪽이 정한 2차 키(경로 비교 키·Spawn 순번)가 순서를 정한다.
