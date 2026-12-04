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
- 따옴표는 ICU의 `DOUBLE_OPTIONAL` 규칙이다: `'`가 `{`·`}`·`#`·`|` 앞에 올 때만 인용을 시작하고, `''`는 따옴표 하나다. 그래서 `Don't`는 그대로 쓴다. 지금 `Text::Format`의 `{{`·`}}`는 없앤다.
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
- 데이터는 `ThirdParty/CldrData`(cldr-json의 `plurals.json`·`ordinals.json`·언어별 `numbers.json`·`parentLocales.json`·`likelySubtags.json`, ThirdParty.json에 판·해시·라이선스 Unicode-3.0)로 vendoring한다.
- C# 생성기(`Rocks.Tooling`)가 빌드 때 `Localization/Private/Generated/CldrTables.inl`을 만든다: 복수 규칙은 언어별 조건식을 C++ 함수로(피연산자 n·i·v·w·f·t·e — CLDR 규칙 문법), 숫자 기호와 부모 사슬은 정렬된 표로. 생성은 결정적이다.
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
- Format 이력은 패턴과 인자 값(Text·숫자)을 그대로 가지고 있으므로, 언어가 바뀌면 같은 이력을 새 catalog·규칙으로 다시 푼다. 복수형·조사도 다시 고른다.
- 진단(`missingTranslations`·`staleTranslations`)은 지금과 같다. 로그는 (언어, TextId)마다 한 번만 남긴다(같은 문구가 매 프레임 Warning을 내지 않게, 8.7절).
- 결과가 `Result`인 것은 해석 한도(`TextResolveLimits` — 깊이·작업량) 초과 때문이다. 할당 실패는 Fatal이다(4.8절).
- 작업량 단위: catalog 조회는 이진 탐색 한 번이 1이다(지금처럼 항목마다 1이 아니다 — 7.6절).
