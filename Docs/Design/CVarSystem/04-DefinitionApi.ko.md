## 4. 정의 API

공개 헤더는 `Config/CVar.h` 하나다(Config 모듈). 공개 이름은 namespace `rocks::cvar` 안에 둔다. 핸들 타입(`CVar`·`BootCVar`·`CVarGroup`·`ConsoleCommand`)은 `rocks` 바로 아래에도 using으로 둔다(정의 문장을 짧게 하기 위해서다).

### 4.1 지원 타입

| `T` | 기본값 철자 | `Get()` 반환 | 저장 |
|---|---|---|---|
| `bool` | `true` | `bool` | 1 byte |
| `int32`·`int64` | `512`·`int64{1} << 40` | 값 | 4·8 byte |
| `float`·`double` | `8000.f`·`1.0` | 값 | 4·8 byte |
| enum class | `ShadowQuality::High` | enum | 기저 정수 |
| `String` | `"vulkan"` | `StringView`(7.1절 수명) | 불변 문자열 블록 참조 |
| `Name` | `cvar::Var<Name>("x", "Default")` | `Name` | Name 토큰 |

`T`는 기본값에서 추론한다. 문자열 리터럴은 전용 overload `Var(StringView, const char (&)[N])`가 받아 `String` 변수를 만든다(일반 템플릿은 `const char*`로 추론하므로 따로 둔다). `Name`은 pool 토큰이라 상수로 만들 수 없으므로, 핸들은 기본값을 `StringView`로 담고 `Register`가 문맥의 NamePool에 intern한다. 다른 타입은 `static_assert`로 거부한다.

### 4.2 빌더

```cpp
namespace rocks::cvar {

// 진입점이다. T는 기본값에서 추론한다.
template <class T> constexpr VarBuilder<T> Var(StringView name, T defaultValue) noexcept;
template <class T> constexpr BootVarBuilder<T> Boot(StringView name, T defaultValue) noexcept;
constexpr GroupBuilder Group(StringView name, int32 defaultLevel) noexcept;
// 명령 함수는 템플릿 인자다(아래 4.2절 끝 — 함수 포인터 값은 상수 평가에서 타입을 지울 수 없다).
template <auto Function>
constexpr CommandBuilder<Function> Command(StringView name) noexcept;

template <class T>
class VarBuilder {
public:
    VarBuilder(const VarBuilder&) = delete;
    VarBuilder(VarBuilder&&) = delete;

    // 공통
    constexpr VarBuilder&& Help(StringView text) && noexcept;          // 필수
    constexpr VarBuilder&& Category(StringView category) && noexcept;  // cvar.find 분류
    // ValidateArg<T>는 String·Name이면 StringView, 그 밖에는 const T&다.
    constexpr VarBuilder&& Validate(StringView (*check)(ValidateArg<T>) noexcept) && noexcept;
    // 수(int32·int64·float·double)만
    constexpr VarBuilder&& Range(TypeIdentityT<T> minimum, TypeIdentityT<T> maximum) && noexcept;
    constexpr VarBuilder&& Clamp() && noexcept;                        // Range가 있어야 한다
    // 플래그
    constexpr VarBuilder&& Cheat() && noexcept;
    constexpr VarBuilder&& Replicated() && noexcept;
    constexpr VarBuilder&& UserSetting() && noexcept;                  // 사용자 층에 저장 가능
    constexpr VarBuilder&& ConsoleReadOnly() && noexcept;              // 콘솔 층만 거부

    // 끝에서 CVar<T>로 바뀐다. consteval이라 모든 검사가 컴파일 때 끝난다.
    consteval operator CVar<T>() && noexcept;
};

} // namespace rocks::cvar
```

- `Validate`는 갈무리 없는 람다(함수 포인터)다. 통과면 빈 `StringView`, 위반이면 이유(영어 리터럴)를 돌려준다. 검증 함수는 순수해야 하고(입력 값만 본다) 상수 평가가 가능해야 한다. 기본값도 이 함수로 컴파일 때 검사한다.
- `float`·`double` 값은 NaN·무한대를 늘 거부한다(`Range`·`Clamp`와 무관 — 보정하지 않는다). 컴파일 때 기본값(`CVarError_DefaultOutOfRange`)과 실행 때 `Set`·층 입력(`ValueOutOfRange`) 모두 같은 검사 함수다.
- `String`·`Name` 변수의 검증 함수는 `StringView`를 받는다(`StringView (*)(StringView) noexcept`). 핸들이 기본값을 `StringView` 상수로 담고, `String`은 할당이 필요해 상수 평가로 만들 수 없기 때문이다. 실행 중 쓰기도 값 텍스트를 `StringView`로 넘겨 검사한다. 예: 로깅의 `log.levels`는 `.Validate(CheckLogLevelsSyntax)`이고 문법만 본다(Logging L18).
  ```cpp
  CVar<int32> Samples = cvar::Var("render.aa.samples", 4).Help("MSAA sample count")
      .Validate([](const int32& value) noexcept -> StringView {
          return (value & (value - 1)) == 0 ? StringView{} : "must be a power of two";
      });
  ```
- `BootVarBuilder<T>`는 `Help`·`Category`·`Range`·`Validate`·`UserSetting`만 가진다. `Clamp`·`Cheat`·`Replicated`가 없으므로 부르면 컴파일 오류다. "바꾸면 재시작해야 적용"인 값은 `BootCVar` + `UserSetting()`이다(9절 — 따로 `RequiresRestart` 플래그를 두지 않는다).
- **핸들은 정적 저장 기간이어야 한다**(namespace 범위나 static 멤버). 핸들 타입은 `operator new`·`new[]`(placement 포함)를 지워 힙 생성이 컴파일 오류다. 함수 안 지역 핸들도 컴파일은 되므로 `Register`가 Debug·Development 빌드에서 핸들 주소가 호출 스레드 스택 범위 안이면 `InvalidArgument`로 거부한다. Policy `cvar-registration`은 함수 본문 안의 핸들 정의, 비정적 멤버 핸들, `thread_local` 핸들, `const`·`constexpr` 핸들(내부 링크라 헤더에 두면 TU마다 별개 핸들이 된다), 핸들 타입 별칭(`using`·`typedef` — 정의를 lexical하게 따라갈 수 없다)을 거부한다.
- **정의 텍스트 규칙**(컴파일 때 검사): 이름은 소문자 점 경로이고 `MaxVarNameBytes`(128) 이하, 도움말·분류·String 기본값은 NUL 없는 유효 UTF-8이고 각 한도(`MaxVarHelpBytes` 1024·`MaxVarCategoryBytes` 64·`MaxVarDefaultTextBytes` 4096) 이하다. Name 기본값은 출력 가능한 ASCII(0x20–0x7E)이고 1,023 byte 이하다. NFC 판정(consteval에서 할 수 없다)을 ASCII 한정으로 대신한다 — 이름과 Name 기본값은 ASCII라 늘 NFC다. 위반은 `CVarError_TextTooLong`·`CVarError_InvalidUtf8`·`CVarError_NameDefaultNotAscii`다.
- `&&` 체인과 복사·이동 삭제는 `auto b = cvar::Var(...).Help(...)`를 막는다. 진입점 하나만 받는 `auto b = cvar::Var(...)`는 prvalue 생략으로 컴파일되지만, 빌더에는 `Get`·`Set`이 없고 `Register`는 핸들만 받으므로 쓰는 순간 오류다.
- `GroupBuilder`는 11절이다. `CommandBuilder<Function>`은 `Help`(필수)·`Category`·`Cheat`를 가진다. 명령 함수는 `Result<void> (*)(cvar::CommandContext&, Args...) noexcept`이고 `Args`는 bool·int32·int64·float·double·`StringView`·이름 표가 있는 enum이다(`MaxCommandArguments` 8개까지). 함수를 템플릿 인자(`cvar::Command<&Teleport>("cheat.teleport")`)로 받는 까닭: `ConsoleCommand`는 상수 초기화되는 타입 하나여야 하는데, 함수 포인터 값을 실행 시 인자로 받으면 그 서명을 지우는 변환(`reinterpret_cast`)을 상수 평가에서 할 수 없다. 템플릿 인자면 서명대로 만든 호출 함수(`InvokeCommand<&Teleport>`)의 포인터 하나를 담으면 된다. 지원하지 않는 매개변수 타입은 `static_assert`(`Command parameters must be bool, int32, int64, float, double, StringView or a named enum class`)다. 리플렉션 struct·수학 타입 인자는 함수 리플렉션(CU2)과 함께 더한다(20절 CVR6 메모).

### 4.3 컴파일 때 잡는 오류

| 경우 | 방법 | 메시지(영어) |
|---|---|---|
| bool·enum·String·Name에 `Range`·`Clamp` | `static_assert` | `Range() is only available for numeric CVars (int32, int64, float, double)` |
| 지원하지 않는 `T` | `static_assert` | `CVar type must be bool, int32, int64, float, double, String, Name or an enum class` |
| 빌더를 `auto`로 받음 | 복사·이동 삭제(체인은 `VarBuilder&&` 반환) | 삭제된 생성자 진단 |
| 빌더에 `Get`·`Set` | 멤버가 없다 | 멤버 없음 진단 |
| 도움말 없음, 이름 문법 위반(Config D7), `Range` 최소 > 최대, 기본값이 범위·enum 표·`Validate` 위반, `Range` 없는 `Clamp` | consteval 변환 안에서 constexpr이 아닌 표지 함수(`CVarError_MissingHelp` 등)를 부른다 | 컴파일러 진단에 표지 함수 이름이 나온다(LogCategory와 같은 방식) |
| `CVar<int32> X = cvar::Var("x", 1.f)` | 변환 연산자가 `CVar<T>`만 만든다 | `CVar type must match the default value type` |
| enum에 이름 표 없음, 표 크기와 `Count` 불일치 | `static_assert`(4.4절) | 4.4절 |
| `BootCVar`에 `Set`·`Clear`, 프리셋 항목·`ScopedOverride`에 `BootCVar` | 멤버 없음·삭제된 overload + `static_assert` | `BootCVar is fixed at boot; set it in a config file or with --set and restart` |

### 4.4 enum

리플렉션 enum(`ROCKS_ENUM`)은 아무것도 더 쓰지 않는다. 이름은 생성 메타데이터에서 온다(14.1절). 리플렉션 밖 enum(.cpp 안의 enum 등)은 같은 namespace에 `CVarEnumNames`를 둔다. ADL로 찾는다.

```cpp
enum class DebugView : int32 { None, Normals, Depth, Count };

constexpr Span<const StringView> CVarEnumNames(DebugView) noexcept {
    static constexpr StringView names[] = {"None", "Normals", "Depth"};
    return names;
}

// 값을 직접 정한 enum은 이름·값 쌍이다.
enum class Tier : int32 { Low = 10, High = 20 };

constexpr Span<const cvar::EnumEntry> CVarEnumNames(Tier) noexcept {
    static constexpr cvar::EnumEntry entries[] = {{"Low", 10}, {"High", 20}};
    return entries;
}
```

- 찾는 순서: 리플렉션 enum → `CVarEnumNames(E{})`(requires 식으로 탐지). 둘 다 없으면 `static_assert`: `enum CVar needs names: mark the enum ROCKS_ENUM() or define constexpr CVarEnumNames(E) in the enum's namespace`.
- enum에 `Count` 열거자가 있으면 표 크기와 같아야 한다(`static_assert`: `CVarEnumNames(E) size must equal E::Count`). `Count`는 값이 아니다.
- 저장은 기저 정수, `Get()`은 `E`다. 입력은 이름(ASCII 대소문자 무시) 또는 수이고, 표시는 `3 (High)`다. 표에 없는 값은 거부한다.
