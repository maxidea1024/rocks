## 4. 코드 문구: Loc

### 4.1 쓰는 모습

```cpp
#include <Localization/Loc.h>

menu.AddEntry(Loc("Transform.Copy", "Copy"), copyAction);
menu.AddEntry(Loc("Transform.Paste", "Paste"), pasteAction,
              {.toolTip = Loc("Transform.PasteToolTip", "Paste values from the clipboard.")});

// 번역자용 정보(같은 영어가 뜻이 다를 때, 문맥·글자 수 한도가 필요할 때)
Loc("File.Open", "Open", {.note = "Verb. Opens a file."})
Loc("Hud.Ok", "OK", {.note = "Confirm button on the pause menu.", .maxChars = 8})

// 여러 번 쓰는 문구는 파일·헤더 상수로 (Loc은 consteval이라 constexpr 상수가 된다)
constexpr TextLiteral EmptyThemeText = Loc("ColorTheme.Empty", "No Colors Added Yet");

// 인자 있는 문구 — 인자 이름은 PascalCase(Sparks 라벨과 같은 표기)
Text message = Loc("Asset.DeleteConfirm", "Delete {Count, plural, one {# asset} other {# assets}}?")
                   .Format({{"Count", selection.Count()}});

// 번역하지 않는 고정 문구, 실행 중 값
MakePlainLabel(*shaper, Invariant("X"), fontSize);
Text path = Text::FromValue(asset.Path().View());
```

`rocks` namespace 밖의 게임 코드는 `rocks::Loc`으로 쓰거나 함수 안에서 `using rocks::Loc;`을 쓴다(cpp의 namespace 범위 using 선언은 유니티 빌드 규칙으로 금지).

### 4.2 API

파일은 Localization 모듈 `Localization/Loc.h`다(Core 층 — `Core/Source/Runtime/Localization`).

```cpp
namespace rocks {

// 번역자에게 주는 정보다. 실행 파일에 남지 않는다(수집 도구가 소스에서 읽는다).
struct LocInfo {
    const char* note = nullptr;  // 문맥 설명(영어). 쓰인 화면, 품사, 인자 값의 예
    uint32 maxChars = 0;         // 번역문 글자 수(코드포인트) 한도, 0 = 없음
};

// 코드에 쓴 문구 하나다. Loc·Invariant만 만들 수 있다(멤버·생성자 private, Loc·Invariant가
// friend). 그래서 실행 중 문자열로 TextLiteral을 만들 수 없고, 모든 TextLiteral은 컴파일 때
// 검사를 거친 문자열 리터럴이다(Core LogCategory의 consteval 생성자와 같은 방식).
class TextLiteral {
public:
    constexpr StringView Key() const noexcept;     // Invariant이면 빈 값
    constexpr StringView Source() const noexcept;
    constexpr bool IsInvariant() const noexcept;

    // 인자를 넣은 Text다. 인자 이름 집합은 원문의 인자 이름 집합과 같아야 한다(4.6절).
    // 중괄호 목록을 배열 참조로 받는다(std::initializer_list는 런타임 STL 정책상 쓰지 않는다).
    template <usize Count>
    Text Format(const TextArgument (&arguments)[Count]) const noexcept;
    Text Format(Span<const TextArgument> arguments) const noexcept;   // 미리 만든 인자 배열

private:
    ...
};

template <usize KeyBytes, usize SourceBytes>
consteval TextLiteral Loc(const char (&key)[KeyBytes], const char (&source)[SourceBytes],
                          LocInfo info = {});

template <usize SourceBytes>
consteval TextLiteral Invariant(const char (&source)[SourceBytes]);

}
```

- `LocInfo`는 `Loc`이 검사만 하고 `TextLiteral`에 담지 않는다. 필드는 지정 초기화(`{.note = "...", .maxChars = N}`)로만 쓰고 값은 리터럴이다(수집 도구가 읽을 수 있게).
- `Loc`·`Invariant`는 매크로가 아닌 함수라 `rocks` namespace 규칙을 따른다. 다른 헤더의 이름과 부딪치지 않고 유니티 묶음 사이로 새지 않는다(LR3). 접두어 `ROCKS_`도 필요 없다.
- 인자 목록은 `const TextArgument (&)[Count]` 템플릿으로 받는다. 중괄호 목록에서 개수를 추론하므로 `{{"Count", n}}`이 그대로 된다. `std::initializer_list`는 런타임 STL 정책(`runtime-stl`)상 API에 쓰지 않는다.
- `Text::FromValue(StringView)`는 실행 중 값(사용자 입력, 경로, 숫자 문자열)을 번역하지 않는 Text로 만든다. 지금 `Text::Invariant(Allocator&, StringView)`의 새 이름이다(4.7절 — 자유 함수 `Invariant`와 이름이 겹쳐 lexer가 구분하지 못하고, `Text` 클래스 안에서 자유 함수를 가리는 문제를 없앤다). 문자열 리터럴이나 파일 안 문자열 상수(`constexpr StringView X = "..."`)를 넘기면 정책 검사 오류다(고정 문구는 `Loc` 또는 `Invariant`로 — 3.5절 LP3).

### 4.3 키와 정체성

- **키 문법**: `Segment ('.' Segment)*`, `Segment = [A-Za-z0-9_]+`. 길이는 `MaxTextKeyBytes`(128) 이하. 대소문자를 가린다. 첫 segment는 영역(`Transform`, `ColorTheme`, `Shell`, `Hud`), 나머지는 PascalCase를 권한다.
- **키는 하나의 이름 공간이다.** 파일·모듈 namespace가 없다. 같은 키를 여러 곳에서 같은 원문으로 쓰면 같은 문구다. 원문·메모·글자 수 한도가 다르거나, 대소문자만 다른 키가 있으면 `text-check`가 모든 자리를 함께 오류로 보고한다(7.4절).
- **출처별 규칙**: 엔진 모듈의 키는 접두 없이 쓴다. 엔진 플러그인·프로젝트 플러그인의 키는 첫 segment가 플러그인 이름이어야 한다(`MyPlugin.Panel.Title`). 프로젝트 모듈은 엔진이 쓴 키를 다른 원문으로 쓸 수 없다. 이 규칙은 `text-check`가 모듈 소유(빌드 그래프)로 검사한다. 한 언어 안에서 엔진·프로젝트·플러그인 catalog를 합칠 때(출처 병합 — 8.2절) 같은 TextId가 다른 원문으로 두 출처에서 오면 두 출처를 적은 오류로 `SetCulture`가 실패한다.
- **키는 필수**다(LD2). 원문을 고쳐도 키가 그대로이므로 번역이 남고 낡음 표시만 붙는다(LR5).
- **TextId** = `DeriveGuid("Rocks.Text.CodeKey.v2", [key])`(`CodeKeyTextId` — `Localization/CodeTextId.h`). 원문은 넣지 않는다. 지금 `CodeTextId`(v1 — namespace와 key)를 대체한다. v1은 셸의 `LocalizedTextDesc`가 쓰므로 LZ2에서 그와 함께 지운다.
- **sourceRevision** = `DeriveGuid("Rocks.Text.CodeSource.v1", [source]).high`, 0이면 1. 지금 `CodeTextSourceRevision`과 같다.
- id·revision은 리터럴이 처음 Text가 될 때 한 번 계산한다(4.4절 intern). 컴파일 때 계산(constexpr BLAKE3)은 모든 `Loc`의 컴파일 시간을 늘리므로 하지 않는다.

### 4.4 TextLiteral에서 Text로

- `TextLiteral` → `Text`는 암묵 변환이다. 그래서 `AddEntry(Loc(...), ...)`가 바로 된다.
- 변환은 C++ 리터럴을 **intern 표**에 넣는다: (key, source)의 빠른 해시로 찾고, 없으면 key·source를 문구 allocator(4.8절)에 복사한 Localized 노드(Invariant 리터럴은 Invariant 노드)를 만들어 넣는다. 노드에는 id·revision을 미리 채운다. 같은 리터럴의 두 번째 변환부터는 찾기만 한다.
- intern은 C++ `Loc`·`Invariant` 변환에만 쓴다. 에셋·네트워크·스크립트에서 온 문구는 intern하지 않는 보통 노드(참조 계수)다(4.9·6.3절). 그래서 노드 수의 상한은 실행 파일에 든 리터럴 수이고, 신뢰할 수 없는 데이터가 표를 키울 수 없다.
- intern 노드는 프로세스 끝까지 산다(해제하지 않음). 그래서 Text가 모듈 이미지의 문자열을 가리키지 않는다. C++ 모듈을 실행 중 내리거나(ModuleLoader ML6) Sparks 모듈을 다시 읽어도 이미 만든 Text는 그대로 유효하다. 노드 수는 서로 다른 리터럴 수가 상한이다.
- intern 표는 읽기에 잠금 없는 해시 표(쓰기만 잠금)다. 빠른 길로 리터럴 주소(key·source 포인터)를 먼저 찾고, 없을 때만 내용 해시로 찾는다. 모듈을 내릴 때 ModuleLoader가 그 이미지 주소 범위를 알려 주면 그 범위의 주소 항목을 지운다(노드는 남는다). 그래서 같은 주소에 다른 모듈이 올라와도 잘못된 노드를 돌려주지 않는다.
- **구현(LZ1b)** — `Localization/Private/TextIntern.cpp`:
  - 주소 표: (key 주소, source 주소) → 노드. 칸은 원자 포인터이고 읽기는 잠그지 않는다. 쓴 칸이 절반을 넘으면 살아 있는 항목만 옮긴 두 배 표를 게시한다. 옛 표와 항목은 잠그지 않는 읽기가 볼 수 있어 해제하지 않는다(개수는 리터럴 수와 실행 중 모듈 해제 횟수로 묶인다).
  - 내용 표: (형태, key, source) → 노드. 주소 표에 없을 때만 잠금 아래에서 찾는다(리터럴 주소마다 한 번). 같은 문구가 다른 모듈·주소에서 와도 노드는 하나다.
  - intern 노드는 참조 계수를 쓰지 않는다(`Clone`·해제가 건너뛴다 — 매 프레임 변환해도 잠금·원자 연산이 없다). 노드는 키도 가진다(내용 비교와 LZ1d CodeLiteral).
  - intern 노드는 시험 override(4.8절)와 무관하게 늘 기본 문구 allocator에 만든다(시험 allocator보다 오래 살아야 한다).
  - 모듈 내림 통지는 `ForgetTextLiteralAddresses(begin, end)`(`Localization/TextMemory.h`)다. 실행 중 모듈 해제(ModuleLoader ML6)가 아직 없어 부르는 곳은 ML6에서 더한다.
  - `TextArgumentValue`는 `TextLiteral`도 받는다. 리터럴의 키·원문 뷰를 값으로 담는다(`Loc(...)`은 언제나 임시 값이라 주소를 담으면 `const TextArgument args[] = {{"Name", Loc(...)}}` 같은 선언이 끝날 때 허상이 된다 — LZ1b 리뷰). `Format`이 intern 노드로 바꿔 공유한다.
  - 원문 UTF-8 검사(LD28)는 주소 표에 없는 느린 길에서 잠금을 잡기 전에 한다(log sink·Fatal 처리가 `Loc`을 변환해도 잠금에서 멈추지 않게).
- HUD처럼 매 프레임 `Loc(...).Format(...)`을 부르는 코드가 있으므로, LZ1 완료 조건에 변환·`Format` 비용 측정(호출당 시간, 할당 수)을 넣는다.
- `Text`는 지금처럼 포인터 하나다. 새 형태를 더하지 않는다(코드 문구는 Localized 노드, `Invariant`는 Invariant 노드).
- 노드는 두 표지를 가진다. **코드 문구** 표지(C++ `Loc`·Sparks `Loc`·CodeLiteral에서 온 것 — 4.9·6.4절이 쓴다)와 **패턴** 표지(5.2절 — 해석 때 서식 문법으로 읽을지).
- 변환 중 할당 실패는 Fatal이다(`"Out of memory while interning a text literal"`). 변환은 암묵이라 실패를 돌려줄 자리가 없고, 문구 allocator의 할당 실패는 프로세스가 더 진행할 수 없는 상태이기 때문이다(4.8절).

### 4.5 컴파일 때 검사

`Loc`·`Invariant`가 `consteval`이므로 아래는 모두 컴파일 오류다. 오류 위치는 호출 자리다. 실패 이유는 영어 이름의 비-constexpr 함수를 부르는 방식으로 컴파일러 메시지에 드러내고, 위치를 인자로 넘긴다(예: `TextSourceHasUnclosedBrace(17)` — 원문의 17번째 byte).

| 검사 | 한도·규칙 |
|---|---|
| 키 문법·길이 | 4.3절, `MaxTextKeyBytes` 128 |
| 원문 비어 있음 | 거부 |
| 원문 UTF-8 | 유효해야 함 — **컴파일 때가 아니라 첫 변환 때 검사(Fatal)**, 수집 도구도 본다(LD28) |
| 원문 NUL | 없어야 함(내장 strlen `platform::CStringLength`로 비교 — 해석 루프 없음) |
| 원문 길이 | `MaxTextLiteralBytes` 4096(실행 중 값의 상한 `MaxTextSourceBytes` 16 MiB와 다른 상수) |
| 원문 서식 문법 | 5.2절 문법(인자가 없어도 검사 — 5.2절 "모든 문구는 패턴"), 중첩 깊이 `MaxTextFormatDepth` 8. 표지 함수 `detail::LocError_Pattern*`(오류 종류마다 하나, 인자는 원문 byte 위치) |
| 메모 | `MaxTextNoteBytes` 512(길이만 — UTF-8은 수집 도구가 본다, 메모는 실행 파일에 남지 않는다) |
| 글자 수 한도 | `maxChars`가 0이 아니면 원문 글자 수(코드포인트, 서식 문법 제외 — 선택 인자는 가장 긴 case, 인용 `''`는 한 글자) 이하(`detail::LocError_SourceLongerThanMaxChars`), `MaxTextMaxChars` 4096 이하 |
| `Invariant` 원문 | 비어 있지 않음·NUL 없음·길이(UTF-8은 첫 변환 때). 서식 문법 검사 없음(글자 그대로 — 5.2절) |
| 변수·조립한 문자열 | 인자 타입이 문자 배열 참조이고 `consteval`이라 상수가 아니면 거부 |

- 서식 문법 파서는 constexpr 구현 하나를 consteval 검사·실행 중 해석·`LocalizationTools`·SparksCompiler가 같이 쓴다(파서가 갈라지지 않게, golden 말뭉치 공유).
- constexpr 문자 배열 변수(`Loc(kKey, kSource)`)는 컴파일은 되지만 수집 도구가 읽지 못한다. 수집 도구가 리터럴이 아닌 인자를 파일·행과 함께 오류로 보고한다(7.3절). 정책은 "`Loc`의 인자는 문자열 리터럴을 직접 쓴다"이다.
- 표지 함수 이름은 `detail::LocError_EmptyKey`·`LocError_KeyEmptySegment(byte)`·`LocError_KeyInvalidCharacter(byte)`·`LocError_EmptySource`·`LocError_SourceContainsNul(byte)`·`LocError_NoteTooLong`·`LocError_MaxCharsTooLarge`·`LocError_NotNullTerminated`이고, 길이는 static_assert(`"Text key exceeds MaxTextKeyBytes"`·`"Text source exceeds MaxTextLiteralBytes"`)다. 음성 컴파일 시험은 Rocks.ToolTests `Native.LocCompilerContracts`다.
- **컴파일 시간 측정(LZ1b, clang 22 `-fsyntax-only`, `Loc` 1만 개 TU, 원문 약 70 byte)**: 원문 UTF-8·NUL을 byte 루프로 보던 첫 구현은 4.3초(검사 없는 기준 0.3초 — `Loc` 하나에 약 0.4 ms)였다. 템플릿 인스턴스화는 비용이 거의 없고(검사 없는 consteval 템플릿 0.38초), 상수 평가기의 루프 한 바퀴가 약 1.4 µs라 원문 byte 수에 비례했다. 원문을 훑지 않게 바꾼 뒤(UTF-8은 첫 변환, NUL은 내장 strlen) 0.55초(기준 0.14초 — `Loc` 하나에 약 40 µs, 남은 비용은 키 문법 루프)다. 최대 길이 원문(4096 byte)·키(128 byte)는 기본 constexpr 단계 한도 안에서 통과한다. LZ1c의 서식 문법 검사도 같은 이유로 `{`·`}`가 없는 원문은 훑지 않는다(내장 memchr — `platform::FindByte`, `'`만 있는 원문은 문법 오류가 있을 수 없다).
- **서식 검사 컴파일 시간(LZ1c, 같은 조건, 기준 약 0.2–0.3초)**: 원문을 파서로 읽는 첫 구현은 `{Name}` 하나 든 원문 1만 개 3.7초, plural 원문 1만 개 8.2초였다. clang 상수 평가기는 루프 한 바퀴와 함께, 초기화하지 않은 배열도 칸마다 값을 만들어 인자 64칸·case 32칸 배열이 `Loc`마다 비쌌다(배열을 4칸으로 줄인 실험에서 1.27초·2.76초). 그래서 (1) 글자 구간은 다음 문법 문자까지 memchr로 건너뛰고, (2) 글자 수는 `maxChars`가 있을 때만 세고, (3) 컴파일 때 검사(`ValidateTextPattern`)는 작은 칸(인자 4·case 6)으로 먼저 읽고 칸이 차면 전체 칸으로 다시 읽는다. 결과는 인자 없는 원문 약 0.7초, `{Name}` 원문 약 1.4초, plural 원문 약 3초(1만 개)다. clang의 새 상수 해석기(`-fexperimental-new-constant-interpreter`, 바이트코드 해석기)는 같은 파일을 절반쯤으로 줄인다. 사용자 결정(2026-12-04)으로 모든 C++ 번역 단위에 켜 보았으나, clang 22.1.8이 평범한 시험 코드에서 접근 위반(0xC0000005)으로 죽었다(`Core/Tests/StringTests.cpp:269` `value.SliceBytes(0, value.ByteCount()) == value`, `Core/Tests/LoggerTests.cpp:390` `graphics.Matches(LogGraphics) && ...` — `if` 조건을 상수로 접어 보는 중 바이트코드 해석기 안). 어느 코드에서든 컴파일러가 죽을 수 있어 되돌렸다(LD30). 새 clang 판으로 올릴 때 같은 두 파일로 다시 시험한다.
- 컴파일 시간: LZ1 완료 조건에 측정을 넣는다(`Loc` 1만 개 TU의 컴파일 시간, clang `-fconstexpr-steps`·MSVC `/constexpr:steps` 기본값 안에서 최대 길이 원문이 통과하는지). 빌드 시간은 최우선 과제이므로 측정값이 크면 파서를 먼저 줄인다.

### 4.6 인자

```cpp
// 인자 값 하나다. Text·TextLiteral·정수·실수를 받는다.
class TextArgumentValue {
public:
    TextArgumentValue(const Text& value) noexcept;
    TextArgumentValue(TextLiteral value) noexcept;
    template <typename Integer>
        requires(std::is_integral_v<Integer> && !std::is_same_v<Integer, bool> && !IsCharType<Integer>)
    TextArgumentValue(Integer value) noexcept;   // int64 또는 uint64로 보관
    template <typename Real>
        requires std::is_floating_point_v<Real>
    TextArgumentValue(Real value) noexcept;      // double로 보관
};

struct TextArgument {
    StringView name;            // 원문의 {Name}
    TextArgumentValue value;
};
```

- 정수·실수 생성자는 제약 template이다. `usize`가 `unsigned long`인 플랫폼(Mac·Android·Linux)에서도 모호하지 않고, `bool`·`char` 계열은 받지 않는다(실수로 숫자가 되지 않게).
- 값은 `Format`이 이력 노드로 복사하므로 호출 뒤 수명이 필요 없다.
- 숫자를 문자열로 바꿔 넘기지 않는다. 숫자 그대로 넘겨야 언어를 바꿀 때 복수형과 숫자 표기가 다시 계산된다(LR6·LR7).
- **이름 검사**: `Format` 때 원문의 인자 이름 집합과 비교한다. 모자라거나 남으면 잘못이다. 형식 검사(원문이 숫자를 요구하는 `plural`·`selectordinal`·`number` 자리에 Text)도 같다.
- **처리는 패턴의 출처로 나눈다.** 패턴이 코드 문구(C++ `Loc`)면 코드 버그라 계약 위반이다: Debug·Asan·Development는 Error 로그(`"Text format arguments do not match the source of '<key>': missing Count"`) 뒤 Fatal이고, Release는 멈추지 않는다(아래 "LZ21b 구현 규칙"). 빈 패턴, `MaxTextArguments` 초과, 잘못된 인자 이름, 빈 Text 인자, 같은 이름 두 번도 같은 계약 위반이다(LZ1a). 패턴이 데이터(에셋 문구)면 디자이너의 데이터 편집이 에디터를 죽이지 않도록 언제나 Error와 원문 패턴 그대로의 Text다(화면에 `{Name}`이 보여 문제가 숨지 않는다). Sparks는 컴파일 때 대조하므로 실행 중에는 생기지 않는다.
- `IsCharType`(구현 이름 `detail::IsTextCharType`)은 Localization 안에 둔다(`char`·`wchar_t`·`char8_t`·`char16_t`·`char32_t` — Base에 없음).
- 번역문은 원문 이름의 부분집합만 쓸 수 있다. 이는 들어오는 문(7.9절)이 막는다.
- 지금 `Text::Format`의 "쓰지 않는 인자 허용" 규칙은 원문 기준으로 거부로 바꾼다.
- **구현(LZ1c)** — `Localization/Private/TextFormatCheck.cpp`:
  - pattern은 원문을 가진 Text(Localized·Invariant)여야 한다(아니면 계약 위반). intern한 Loc은 intern 때 모아 둔 인자 목록을, 그 밖은 `Format` 때 원문을 읽는다.
  - "코드 문구"는 intern 노드(`Loc`·`Invariant`)와 Invariant·`FromValue` pattern이다. 불일치·문법 오류는 원인(키 또는 TextId, 빠진·남은·종류가 틀린 인자 이름)을 Error 로그로 남긴 뒤 Fatal이다(Release는 LZ21b). "데이터"(intern 아닌 Localized — 에셋)는 Error 로그 뒤 pattern 그대로를 돌려준다.
  - 인자 이름 규칙은 PascalCase(`[A-Z][A-Za-z0-9]*`)다. 넘긴 값의 종류는 Text·코드 문구가 Text, 정수·실수가 Number다. `{Name}`·`josa` 자리는 어느 쪽이든 받는다.

- **LZ21b 구현 규칙 — 배포 빌드에서는 멈추지 않는다**(2026-12-28, 조율 세션 요청). 문구를 만들다 멈추면 그 문구가 알리려던 일보다 피해가 크다: 저장 실패를 알리는 창이 인자 하나 때문에 에디터를 끝내면 저장하지 못한 작업까지 잃는다. UE `FText::Format`은 어느 구성에서도 멈추지 않는다(남는 인자는 무시하고, 모자란 자리는 `{Name}`을 그대로 보인다). 그래서 `Text::Format`의 계약 위반만 `Base/Compiler.h`의 "계약 위반 검사(Fatal)는 모든 구성에서 유지한다"에서 뺀다. 검사는 모든 구성에 그대로 있고 Error 로그도 늘 남긴다. 바뀌는 것은 그다음뿐이다. `Base/Compiler.h`의 주석은 고치지 않는다(모든 파일을 다시 빌드하게 하고, 예외는 이 절이 정본이다). `Text.h`(`Metadata`·`Format`)와 `Loc.h`(`Format`)의 주석도 같은 까닭으로 아직 "모든 구성에서 Fatal"이라고 적혀 있다. 두 헤더의 코드를 고칠 때 이 절에 맞춘다(고친 주석은 11장 LZ21 행의 커밋에 있다). 이 위반은 메모리나 상태를 망가뜨리지 않고, 계속할 때의 값이 아래처럼 분명하다.
  - Debug·Asan·Development: Error 로그 뒤 Fatal(지금과 같다). 틀린 문구를 처음 띄운 사람이 바로 안다. 개발용 에디터도 여기에 든다. 그 전에 잡는 것은 text-check의 인자 대조(7.7절 (3), LZ21a)다.
  - Release(`IsReleaseBuild`): Error 로그 뒤 계속한다.

    | 위반 | 돌려주는 값 |
    |---|---|
    | 쓰지 않는 인자만 남음 | 그 인자를 빼고 만든 문구 |
    | 빈 Text 인자 | 그 자리가 빈 글자인 문구 |
    | 빈 패턴 | 빈 Text |
    | 그 밖(모자란 인자, 종류가 틀림, 문법 오류, 잘못된 이름, 같은 이름 두 번, 너무 많은 인자, 원문이 아닌 패턴, 메타데이터 패턴) | 패턴 그대로의 Text(`{Name}`이 보인다 — 데이터 패턴의 지금 처리와 같다) |

  - 데이터 패턴(에셋 문구)의 처리는 구성과 상관없이 그대로다(Error 로그와 패턴 그대로).
  - 참조 수 넘침은 상태가 이미 망가진 것이라 모든 구성에서 Fatal이다.
  - 두 처리를 어느 구성에서나 시험하도록 시험 전용 공개 헤더 `<Localization/TextContractOverride.h>`의 `ScopedTextContractOverride(TextContractMode)`가 그 범위 동안 **그 스레드의** 처리(`Stop`·`Report`)를 바꾼다. 정책 `test-only-header`가 시험 밖의 include를 거부한다.

### 4.7 지금 코드에서 바뀌는 것

| 지금 | 바뀐 뒤 | 단계 |
|---|---|---|
| `LocalizedTextDesc{namespace, key, source}`, `CodeTextId(ns, key)` | `TextLiteral`, `Loc(key, source)`, TextId v2 | LZ1 |
| `MakeLocalizedText`, `ResolveLocalizedText`, `CheckLocalizedTextTable`, `IsValidLocalizedTextTable` | 삭제(하위호환 없음). 해석은 Element가 한다(9.2절). 셸이 쓰는 동안은 LZ2까지 남긴다 — LZ1 동안은 allocator 인자만 뺀 시그니처(`MakeLocalizedText(desc) -> Result<Text>` — `Text::Localized`가 id·revision을 검사하므로, `ResolveLocalizedText(desc, const TextContextSnapshot&) -> Result<String>`)이고 TextId는 CodeKey v1 그대로 | LZ2 |
| `EditorFramework/Private/Text/ShellTexts.h`·`.cpp`, `enum class ShellText` | 삭제, 쓰는 자리에서 `Loc` | LZ2 |
| `Text::Invariant(Allocator&, StringView)` | `Text::FromValue(StringView)`(이름 변경·allocator 삭제). 지금 약 170곳 | LZ1 |
| `Text::Localized(Allocator&, ...)`·`Text::Integer(Allocator&, ...)`·`Text::Format(Allocator&, ...)`·`ResolveText(Allocator&, ...)`·`CatalogSnapshot::Create(Allocator&, ...)` | allocator 인자 삭제(4.8절) | LZ1 |
| `Text::DeepClone(Allocator&)` | 삭제. 쓰는 곳은 `Clone`으로(노드를 공유해도 문구 allocator가 프로세스 수명) | LZ1 |
| `Text::Clone() -> Result<Text>`(빈 Text는 InvalidArgument) | `Text::Clone() -> Text`(빈 Text의 사본은 빈 Text, 참조 수 넘침은 Fatal) — 쓰는 자리의 `Result` 처리를 없앤다 | LZ1 |
| `Text::Format`의 `{{`·`}}` 이스케이프, `{name}`만 아는 해석 | 5.2절 문법(따옴표 규칙) — 파서는 LZ1, 복수형·숫자 규칙은 LZ4 | LZ1 |
| `TextArgument{name, const Text*}` | `TextArgument{name, TextArgumentValue}` | LZ1 |
| `Format` 결과 `Result<Text>` | `Text`(4.6절 계약 위반 처리) | LZ1 |

allocator를 받는 Text API는 Localization 밖 여러 모듈이 쓴다. LZ1을 시작할 때 저장소 전체를 grep해 쓰는 곳 전수 목록(모듈·파일·행)을 단계 기록에 남기고 모두 바꾼다. 지금 확인된 곳: UiFramework(EditableTextBox·EditableTextPresentation·MarkdownView·RichText), UiWidget(WidgetToolTip·WidgetAccessibility·TextLabelWidget), Config(ConsoleSettings), Progress, SplashScreen, Engine, ShaderCompiler, ObjectRuntime·ObjectSerialization(Text 값 쓰기의 `valueAllocator`), Programs(UiDemo·Sandbox), Extras(UnrealExport), 각 모듈의 시험.

### 4.8 문구 allocator

- **Localization의 공개 API는 allocator를 받지 않는다**(사용자 결정, LD15). `Loc`·`Invariant`는 할당이 없고, intern·`Format`·`FromValue`·catalog 생성·해석 결과는 Localization이 가진 **문구 allocator**를 쓴다.
- 문구 allocator는 Localization 모듈이 프로세스 수명으로 갖는 thread-safe allocator다. 정적 소멸 순서 문제를 피하려고 해제하지 않는 정적 저장소에 둔다. 그래서 `Text` 이력의 "allocator는 마지막 노드 반환까지 살아야 한다" 규칙이 쓰는 사람에게서 사라진다.
- 바탕 allocator는 여러 스레드가 동시에 `Format`해도 한 잠금에서 기다리지 않는 것을 고른다. LZ1a에서 Core `BinnedAllocator`(스레드별 캐시 켬, 주소 예약 256 MiB, 넘치는 요청은 `SystemAllocator`)로 정했다. 그 앞에 할당 실패를 Fatal로 바꾸는 얇은 앞단을 둔다. 세 겹 모두 소멸자를 부르지 않는 정적 저장소에 있다.
- **할당 실패**: 문구 allocator의 할당 실패는 Fatal이다. 문구 노드는 작고 수명이 길며, 실패를 화면 문구까지 끌고 갈 자리가 없다. 그래서 `Format`·`FromValue`는 `Result` 없이 `Text`를 돌려준다.
- **누수 확인(LZ1b)**: 기본 문구 allocator에 살아 있는 보통 객체(intern 아닌 Text 노드·catalog) 수를 원자 계수로 센다. 할당 수가 아니라 객체 수인 까닭은 노드 안 `String` 버퍼·해석 결과 `String`도 같은 allocator에 있어 할당 수로는 누수를 가를 수 없기 때문이다. `ReportTextLeaks()`는 0이 아니면 그 수와 함께 Error를 남긴다. 지금 부르는 곳은 시험 실행기(`Programs/FoundationTests` — Core·Foundation·Engine 시험 실행 파일 공용)이고, 모든 시험 뒤에 남은 객체를 시험 실패로 친다. 제품 실행 파일의 보고는 두지 않았다: 로더는 공유 라이브러리를 내리지 않고 자동 종료를 하지 않는 모듈도 있어 Localization 모듈 `Shutdown` 시점에는 다른 모듈의 Text가 정상적으로 남아 있을 수 있다(거짓 Error — LZ1b 리뷰). 모든 모듈 객체가 사라진 뒤의 지점(Launch 마지막 정리)에 보고를 걸 수단이 생기면 그때 더한다(Launch는 부트 모듈이라 Localization에 기댈 수 없다). 시험 override allocator의 객체는 세지 않는다(시험이 자기 allocator로 확인한다).
- **시험의 실패 주입**: 시험 전용 공개 헤더 `<Localization/TextAllocatorOverride.h>`의 `ScopedTextAllocatorOverride`가 그 범위 동안 **그 스레드의** 문구 allocator를 바꾼다(thread-local, 중첩 가능). 다른 스레드의 Text 생성에는 영향이 없다. 여러 모듈의 Tests/가 쓰므로 Private 접근점이 아닌 공개 헤더이고, 시험 소스와 구현 소스(`Localization/Private/TextAllocator.cpp`) 밖의 include는 정책 검사 `test-only-header`(TestAccess 정책)가 거부한다.
  - override 범위 안의 할당 실패는 Fatal이 아니라 실패로 돌아온다: `Result`를 돌려주는 함수(`Localized`·`CatalogSnapshot::Create`·`ResolveText`)는 그 오류, `Text`를 돌려주는 함수(`FromValue`·`Integer`·`Format`)는 빈 Text.
  - 범위 안에서 만든 노드는 자기 allocator를 기억하므로 범위가 끝난 뒤에도 쓰고 풀 수 있지만, 그 allocator가 파괴되기 전에 모두 풀어야 한다. `Allocator` 인터페이스에 live 수가 없어 범위가 직접 단언하지 않고, 시험이 자기 allocator(`DebugAllocator` 등)의 live 할당 0을 확인한다.
- 해석 결과 `String`도 문구 allocator에 만든다. 텍스트 Element가 쥐고 있다가 다시 풀 때 바꾼다.
- 리플렉션의 Text 값 쓰기 경로(`valueAllocator` 인자, "없으면 Unsupported" 규칙, Registry allocator 실패로 Text rollback을 보는 시험 — 리플렉션 확장 13절)는 Text에 대해서는 allocator가 필요 없어진다. LZ1에서 리플렉션 쪽과 맞춰 정리하고, rollback 시험은 override 방식으로 옮긴다.
- 할당 통계는 Core 메모리 통계에 `Localization.Text` 이름으로 잡는다. Core에는 allocator 통계 등록부가 없어 `GetTextMemoryStats()`(`Localization/TextMemory.h` — 기본 문구 allocator의 `AllocationStats`, 살아 있는 보통 객체 수, intern 노드 수, 리터럴 주소 항목 수)를 두었다. 등록부가 생기면 그 이름으로 건다.

### 4.9 영속 형태

- 지금 영속 형태는 Empty 0·Invariant 1·Localized 2다(리플렉션 확장 wire Text 18).
- **CodeLiteral 3**을 더한다: 코드 문구 표지가 있는 값은 **키**로 저장한다(진단용으로 저장 때의 원문을 함께 적는다). 코드 문구를 가리키는 참조다.
- 읽을 때 **코드 문구 등록부**에서 키로 지금 원문·revision을 찾아 노드를 만든다(intern하지 않는 보통 노드 — 4.4절). 등록부는 원문 언어 데이터다: 쿠킹한 게임은 원문 언어 catalog(`en.textcat`에 코드 키 → 지금 원문), 개발 중에는 원문 언어 JSON5(7.1절). 그래서 코드에서 원문을 고치면 에셋에 저장된 값도 새 원문을 보인다(옛 원문이 남지 않는다).
- 등록부에 키가 없으면(코드에서 지운 문구) Error를 남기고 저장된 원문을 보인다. `text-check`는 에셋의 CodeLiteral 키가 코드에 없으면 오류로 보고한다(7.4절).
- 이유: 에셋의 Text 필드 기본값이 코드의 `Loc`이면(`Text displayName = Loc("Item.Default", "Unnamed");`) 저장한 값이 코드 문구인지 에셋 문구인지 구분해야 한다. CodeLiteral은 에셋 수집·재발급 대상이 아니다(6.4절). 코드 문구의 번역을 그대로 쓴다.
- `IsIdentical`은 영속 형태 기준으로 비교한다: 같은 TextId·revision·원문이면 같다. intern 노드와 그것을 저장했다 읽은 노드는 같은 노드이므로 바로 같다.
- 위 넷은 **잎 형태**다. 조합 이력(Format·숫자·대소문자를 바꾼 문구)은 `TryGetPersistentForm`이 Unsupported이고, 저장·전송은 이력째 따로 한다(아래 "LZ7 구현 규칙").
- **구현(LZ1d)**:
  - Localization: `TextPersistentForm::CodeLiteral`(3), `TextPersistentView::key`, `Text::CodeLiteral(key, storedSource, limits)`. 노드의 코드 문구 표지(`codeLiteral`)는 Loc의 intern 노드와 CodeLiteral로 읽은 노드에 선다. `IsIdentical`은 이 표지도 비교한다(같은 id·원문의 에셋 Localized와 다르다). 실행 중 키 검사는 `IsValidTextKey`(Loc.h — Loc의 컴파일 때 규칙과 같다).
  - 읽기 순서: (1) 이 프로세스가 intern한 Loc을 키로 찾는다(intern 표의 키 색인 — 같은 intern 노드를 돌려주므로 할당이 없고 저장 전과 같은 노드다. 같은 키의 원문이 바뀐 Loc이 나중에 intern되면 — 모듈을 다시 읽은 경우 — 키 색인은 그 노드로 바뀐다), (2) 코드 문구 등록부, (3) 저장된 원문. (2)·(3)은 intern하지 않는 보통 노드다.
  - (3)의 알림: 같은 키는 한 번만 알린다(로드마다 쌓이지 않게, 기록은 키 1024개까지). 등록부를 채운 적이 있으면 코드에서 지운 문구라 Error, 아직 원문 언어 데이터를 읽지 않았으면 Warning이다(쿠커·도구가 등록부 없이 에셋을 읽는 경우).
  - 키 규칙은 `Localization/TextKey.h`(`MaxTextKeyBytes`·`IsValidTextKey` — codec 헤더가 consteval Loc까지 끌어오지 않게 따로 둔다).
  - 등록부: `Localization/CodeTextRegistry.h` — `SetCodeTextRegistry(entries)`(통째 바꿈, 전부 받거나 아무것도 바꾸지 않음 — 키 문법·빈 원문·NUL·`MaxTextLiteralBytes`·UTF-8·중복 키 검사), `ClearCodeTextRegistry`, `CodeTextRegistrySize`. 원문 언어 JSON5를 읽어 채우는 쪽은 호스트 TextService다(LZ3h4 — 7.3절 "코드 문구 등록부 채우기", 출시 빌드는 원문 언어 이진 catalog로 `SetCodeTextRegistryFromCatalog` — 7.6절 "LZ5b1b 구현 규칙", TextService 연결은 LZ5b1c).
  - wire(리플렉션 확장 1.2절 wire Text 18): 형태 3 = String 키 + String 원문(저장 당시). textId·revision은 키에서 파생하므로 저장하지 않는다. 키는 비어 있지 않고 `TextWireMaxKeyBytes`(128 — Serialization은 Localization에 기대지 않아 값을 따로 두고 ObjectRuntime codec이 `MaxTextKeyBytes`와 같은지 static_assert로 본다) 이하다. 키 문법은 복원 1단계(FieldValueParse)가 보고 어기면 CorruptData다.
  - JSON(리플렉션 확장 10.4절): `{"key": "<키>", "source": "<원문>"}`. 명령행 출력은 Unsupported(JSON 객체로 쓴다).
  - Progress의 메시지 id는 CodeLiteral에도 낸다(키에서 파생한 TextId).
- **LZ7 구현 규칙 — 조합 이력의 저장·전송 형태**(2026-12-23, UE `FText::SerializeText`가 `ETextHistoryType`과 `FTextHistory_NamedFormat::Serialize`·`FTextHistory_AsNumber::Serialize`로 이력을 싣는 것과 같은 자리 — `Text.cpp` 893행, `TextHistory.cpp` 1261·1774행):
  - **왜**: 복제할 `Text` 속성, 세이브 게임, 그래프 복사가 조합 문구(`Player {Name} joined`)를 만나면 저장 전체가 Unsupported로 실패했다. 푼 글자로 바꿔 담으면 받는 쪽의 언어로 다시 풀 수 없다.
  - **API**(`Localization/TextHistory.h`): `IsComposedText(text)`(Format·숫자·대소문자를 바꾼 문구면 참), `WriteTextHistory(text, out)`(byte를 `out` 뒤에 붙임, 실패하면 `out` 그대로), `CheckTextHistory(bytes)`(만들지 않고 검사만 — 복원 1단계), `ReadTextHistory(bytes)`(검사하고 만듦). `TryGetPersistentForm`은 바꾸지 않는다(잎만 다루는 쓰는 곳 — 인스펙터·에셋 수집·대사 대본 — 이 그대로다).
  - **byte 문법**(little-endian, 앞선 순서): 노드는 표지 u8과 내용이다. 1 Invariant(원문), 2 Localized(id high·low u64, revision u64, 원문), 3 CodeLiteral(키 — 길이 u8, 저장 당시 원문), 4 Format(pattern 노드, 인자 수 u8, 인자마다 이름 — 길이 u8 — 과 값 노드), 5 Integer(i64), 6·7·8 숫자 인자(i64·u64·double 비트), 9·10 UTC·벽시계 시각 인자(i64 tick — LZ8, 5.7절), 11 기간 인자(i64 tick)·12 실수 금액 인자(코드 3 byte, double 비트)·13 단위 금액 인자(코드 3 byte, 단위 자릿수 u8, i64 — LZ9, 5.8절), 14 대문자·15 소문자(원본 노드 — LZ12, 5.10절). 원문은 길이 u32와 UTF-8이다. 뿌리는 4·5·14·15만(잎은 wire Text의 자기 형태를 쓴다 — 한 값에 표기 하나), pattern은 1·2·3만, 6–13은 인자 자리에만, 14·15의 원본은 1–5와 14·15만 온다. 표지 값은 바꾸지 않고 뒤에만 더한다.
  - **한도**: 깊이 64(뿌리 1 — ResolveText의 최대 깊이와 같다), 노드 1024개(공유 노드는 쓰는 자리마다 센다 — DAG가 나무로 펴지며 커지는 것을 막는다), 전체 1 MiB. 쓰기·읽기 모두 넘으면 CapacityExceeded다.
  - **거부**: 문법 밖 표지·자리, 잘림, 남는 byte, 잘못된 UTF-8, id·revision 0, 키 문법, 인자 이름 규칙·중복, 인자 수 `MaxTextArguments` 초과는 CorruptData다(믿을 수 없는 byte — 세이브 파일·네트워크). 메타데이터 문구(6.2절)가 이력 안에 있으면 쓰기가 Unsupported다(단독일 때와 같다).
  - **읽은 Format은 pattern과 인자를 대조하지 않는다.** 코드 문구 pattern의 원문은 읽을 때 키로 찾으므로(위 읽기 순서) 저장 뒤 코드에서 인자를 바꿨거나 상대 빌드가 다르면 인자 집합이 어긋날 수 있다. 데이터 때문에 `Text::Format`의 계약 Fatal이 나면 안 된다. 해석(5.6절)은 없는 인자를 `{Name}` 그대로 보이고 `missingArguments`로 세며, 종류가 다른 인자도 처리한다. 남는 인자는 보이지 않는다.
  - **wire·codec**: wire Text(18)에 형태 4 `Composed`(길이 u64 + 이력 byte, 비면 CorruptData)를 더한다. Serialization은 이력 안을 보지 않는다. ObjectRuntime codec은 encode에서 `WriteTextHistory`, 복원 1단계에서 `CheckTextHistory`, 2단계에서 `ReadTextHistory`를 부른다. 앞 형태의 byte는 그대로다. 2단계 작업량(`ReserveApply`)에는 이력 byte도 원문 글자처럼 청구한다. `FieldValueSame`은 조합 이력을 `Text::IsIdentical`로 견준다(지금까지는 늘 다르다였다). `IsIdentical`은 숫자 인자의 종류와 값(실수는 비트)도 견주므로 저장 byte가 다른 두 이력은 다르다.
  - **에셋 문구 규칙과의 관계**: 이력 안 Localized의 id는 다른 자리의 문구를 가리키는 참조로 본다. 패키지 복제의 재발급(6.4절)·에셋 문구 수집(7.3절)·빌드의 CodeLiteral 키 검사(7.4절)는 이력 안을 보지 않는다(UE 수집도 조합 이력은 모으지 않는다). 이력 안 코드 문구의 번역은 그 코드의 문구 파일에 있다.
  - **네트워크에서 받은 문구(LZ7c — 네트워킹 6.3절 요청)**: `Localization/ReceivedText.h`의 `ReadReceivedCodeText(key, receivedSource)`(잎 코드 문구)와 `ReadReceivedTextHistory(bytes)`(조합 이력)로 읽는다. 결과·읽기 순서·오류는 `Text::CodeLiteral`·`ReadTextHistory`와 같고, 이 프로세스에 없는 키를 로그로 알리지도 알린 키 기록(1024개)에 넣지도 않는다: 키는 상대가 지어낼 수 있어 기록하면 로그를 채우고 진짜 빠진 키의 알림을 가린다. 저장한 데이터(세이브·에셋)는 앞의 두 함수로 읽는다(빠진 키가 숨지 않게). 형식 한도보다 작은 byte 상한은 네트워킹이 읽기 전에 본다. 리플렉션 codec(wire Text)의 복원은 저장한 데이터로 본다. 받은 문구는 `Text::Format`의 pattern으로 쓰지 않는다(상대가 이 프로세스의 `Loc` 키를 고르면 인자 불일치가 계약 Fatal이다).
  - **JSON 표기**는 다음 "LZ17 구현 규칙"이다. **명령행 표기**는 없다(Unsupported — JSON으로 쓴다).
- **LZ17 구현 규칙 — 문구의 JSON 표기**(2026-12-26, UE가 `FTextStringHelper`로 `FText`를 `LOCGEN_FORMAT_NAMED(…)` 꼴 글자로 쓰고 읽는 자리 — `TextStringHelper`가 이력마다 `WriteToBuffer`·`ReadFromBuffer`를 부른다):
  - **왜**: 그래프 복사, 설정 파일, 에셋 정보 출력, 쿠킹 대상 설정이 리플렉션 JSON을 쓴다. 조합 문구가 필드 하나에 있으면 객체 전체의 출력이 Unsupported로 실패했다.
  - **API**(`Localization/TextJson.h`): `WriteTextJson(text, writer)`와 `ReadTextJson(value, report)`가 문구의 모든 꼴(빈 문구·잎·조합)을 쓰고 읽는다. ReflectionText는 객체 꼴을 스스로 해석하지 않고 이 둘을 부른다(문자열·null은 명령행과 같은 해석을 계속 쓴다). 읽기 실패의 `report`는 틀린 값의 위치와 영어 설명이고, 리플렉션은 이를 `InvalidValue` 진단으로 낸다.
  - **꼴**(노드 하나 = JSON 값 하나, 객체의 멤버는 적힌 것과 정확히 같아야 한다):

    | 노드 | JSON |
    |---|---|
    | 빈 문구(필드 자리만) | `null` |
    | Invariant | 문자열 |
    | Localized | `{"id": "<36자 소문자>", "revision": <u64>, "source": "<원문>"}` |
    | 코드 문구 | `{"key": "<키>", "source": "<저장 당시 원문>"}` |
    | Format | `{"format": <pattern 노드>, "args": {"<이름>": <값 노드>, …}}`(인자 순서 유지, 인자가 없으면 `{}`) |
    | Integer | `{"integer": <i64>}` |
    | 숫자 인자 | `{"int64": <i64>}`·`{"uint64": <u64>}`·`{"double": <수>}`(비유한은 `"nan"`·`"inf"`·`"-inf"`. JSON5 문서면 `NaN`·`Infinity`·`-Infinity`도 읽는다) |
    | UTC 시각 인자 | `{"utcTime": "2026-12-26T03:04:05.5Z"}`(읽기는 다른 시간대 표기도 UTC로 바꿔 받는다) |
    | 벽시계 시각 인자 | `{"wallTime": "2026-12-26T03:04:05.5"}`(시간대 표기가 있으면 오류) |
    | 기간 인자 | `{"duration": "[-][일.]시:분:초[.소수부]"}`(Core `TimeSpan` 표기) |
    | 금액 인자 | `{"currency": "USD", "amount": <수>}`, 단위 금액은 `{"currency": "USD", "minorUnits": <i64>, "digits": <자릿수>}` |
    | 대문자·소문자 | `{"upper": <원본 노드>}`·`{"lower": <원본 노드>}` |

  - **뜻은 byte 이력과 같다.** 자리 규칙(뿌리·pattern·인자·대소문자의 원본), 한도(깊이 64·노드 1024·이력 byte 1 MiB), 거부, 코드 문구의 읽기 순서, pattern과 인자를 대조하지 않는 규칙이 모두 위 LZ7과 같다. 쓰기는 `WriteTextHistory`의 byte를 JSON으로 옮기고, 읽기는 JSON을 이력 byte로 옮긴 뒤 `ReadTextHistory`로 만든다 — 두 표기의 규칙이 갈라지지 않는다. 날 숫자(`"Count": 3`)는 받지 않는다: 종류(정수·부호 없음·실수)가 문구의 일부이고 한 값에 표기 하나여야 한다.
  - NaN은 부호와 payload 없이 `"nan"` 하나다(읽으면 양의 quiet NaN — 실수 필드의 JSON과 같다). 빈 평문(`Text::FromValue("")`)은 `""`이고 빈 Text로 읽힌다. 그 밖의 값은 비트까지 왕복한다.
  - 깊이: Format 한 단계가 JSON 두 단계다. JSON 쓰기·읽기의 중첩 한도(기본 128)를 넘으면 그쪽의 CapacityExceeded·DepthLimitExceeded다.
  - 메타데이터 문구(6.2절)는 단독이든 이력 안이든 쓰기가 Unsupported다(위와 같다).
- **스크립트 쪽 API(Sparks 세션 — ScriptRuntime 23.2절 b-D7·b-D8, EI5b3a)**:
  - `Text::ScriptCode(key, source)`: 스크립트 `Loc`의 패턴 Text다. 코드 문구·패턴 표지를 가진 보통 노드(참조 계수 — intern하지 않는다, 4.4절)이고 영속 형태는 CodeLiteral이다. 원문은 스크립트가 가진 지금 원문이다(intern·등록부를 보지 않는다). 검사는 등록부와 같다(키 문법, 빈 원문·NUL·`MaxTextLiteralBytes`·UTF-8) — 여기에 서식 문법(`CheckTextPattern`)을 더한다. 어기면 InvalidArgument다(링크가 바이트코드를 믿지 않고 부른다 — 계약 위반 Fatal이 아니다). Format의 pattern으로 쓰면 비 intern 노드라 원문 인자를 Format마다 다시 읽는다.
  - `Text::FindCodeText(key)`: 실행 중 키 조회다(스크립트 `Text.Find`). 읽기 순서는 CodeLiteral의 (1)·(2)와 같고 (3) 대신 NotFound다. 로그를 남기지 않고 놓친 키를 기록하지 않는다(내부 `FindRegisteredCodeText(key, out, recordMiss = false)` — CodeLiteral의 한 번 알림과 섞이지 않게). 키 문법 밖은 InvalidArgument다.
  - 세 생성 길(CodeLiteral·ScriptCode·FindCodeText)은 private `NewCodeText`(코드 문구 노드 — 키·표지·파생 id·revision)를 함께 쓴다.
  - 시험: `CodeLiteral_ScriptCodeIsAPlainCodeTextPattern`·`ScriptCodeRejectsBadKeysAndSources`·`FindCodeTextLooksUpInternThenRegistryQuietly`·`ScriptCodeAndFindAllocationFailuresLeaveNothing`.
