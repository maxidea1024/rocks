#pragma once

#include <Base/TypeTraits.h>
#include <Localization/Catalog.h>
#include <Localization/TextCurrency.h>
#include <Localization/TextPattern.h>

namespace rocks {

namespace detail {
struct TextNode;
class TextResolver;
class TextInterner;
class TextKeyCollector;
class TextHistoryCodec;
} // namespace detail

class DateTime;
class Text;
class TextLiteral;
class TimeSpan;
struct TextWallClock;

// Text 하나가 받을 수 있는 원문 byte의 상한이다. FromValue·Format의 내부 한도이고, Localized는
// TextCreateLimits로 더 좁힐 수 있다.
inline constexpr usize MaxTextSourceBytes = usize{16} << 20;

namespace detail {

// 서식 인자로 받지 않는 문자 타입이다(실수로 숫자가 되지 않게 — Docs/Design/Localization 4.6절).
// int8·uint8은 문자 타입이 아니므로 숫자로 받는다.
template <typename T>
inline constexpr bool IsTextCharType =
    IsSameV<T, char> || IsSameV<T, wchar_t> || IsSameV<T, char8_t> || IsSameV<T, char16_t> ||
    IsSameV<T, char32_t>;

template <typename T>
inline constexpr bool IsTextIntegerArgument =
    IsIntegralV<T> && !IsSameV<T, bool> && !IsTextCharType<T>;

} // namespace detail

// 서식 인자 값 하나다. Text·코드 문구(TextLiteral)·정수·실수·날짜와 시각(DateTime·
// TextWallClock)·기간(TimeSpan)·금액(TextCurrency)을 받는다(Docs/Design/Localization 4.6절·5.7절·
// 5.8절). Text·TextLiteral은 Format 호출
// 동안만 빌리고, Format이 이력 노드로 보존한다. 숫자는 숫자 그대로 넘긴다 — 문자열로 바꿔 넘기면
// 언어를 바꿀 때 복수형·숫자 표기가 다시 계산되지 않는다.
//
// 사용 예:
//   Text message = Text::Format(pattern, {{"Count", selection.Count()}, {"Name", name}});
class TextArgumentValue {
public:
    TextArgumentValue(const Text& value) noexcept : kind_(Kind::Text), text_(&value) {
    }

    // 코드 문구 인자다(Loc·Invariant — intern 노드를 공유한다). 리터럴의 키·원문 뷰를 값으로 담는다
    // (Loc(...)은 언제나 임시 값이라 주소를 담으면 선언문이 끝날 때 허상이 된다). 정의는
    // Localization/Loc.h에 있다.
    TextArgumentValue(const TextLiteral& value) noexcept;

    template <typename Integer>
        requires detail::IsTextIntegerArgument<Integer>
    TextArgumentValue(Integer value) noexcept {
        if constexpr (IsSignedV<Integer>) {
            kind_ = Kind::SignedInteger;
            signed_ = static_cast<int64>(value);
        } else {
            kind_ = Kind::UnsignedInteger;
            unsigned_ = static_cast<uint64>(value);
        }
    }

    template <typename Real>
        requires IsFloatingPointV<Real>
    TextArgumentValue(Real value) noexcept : kind_(Kind::Real), real_(static_cast<double>(value)) {
    }

    // UTC 시각이다. 문구를 풀 때 OS 지역 시각으로 바꿔 보인다(UE FText::AsDateTime의 기본).
    //   Loc("Example.Saved", "Saved {When, date, medium}").Format({{"When", DateTime::UtcNow()}});
    ROCKS_LOCALIZATION_API TextArgumentValue(const DateTime& utc) noexcept;

    // 바꾸지 않고 그대로 보일 벽시계 시각이다(Localization/TextWallClock.h).
    ROCKS_LOCALIZATION_API TextArgumentValue(const TextWallClock& wall) noexcept;

    // 기간이다({Elapsed, duration} — "1:02:03").
    ROCKS_LOCALIZATION_API TextArgumentValue(const TimeSpan& span) noexcept;

    // 통화가 붙은 금액이다({Price, number, currency} — Localization/TextCurrency.h).
    TextArgumentValue(const TextCurrency& amount) noexcept
        : kind_(Kind::Currency), currency_(amount) {
    }

private:
    enum class Kind : uint8 {
        Text,
        Literal,
        SignedInteger,
        UnsignedInteger,
        Real,
        UtcTime,
        WallTime,
        Duration,
        Currency
    };

    Kind kind_ = Kind::Text;
    const Text* text_ = nullptr;
    // 코드 문구 인자의 키(Invariant이면 데이터가 null)와 원문이다(정적 저장소의 리터럴).
    StringView literalKey_{};
    StringView literalSource_{};
    // 부호 있는 정수이거나, 날짜·시각·기간의 tick이다.
    int64 signed_ = 0;
    uint64 unsigned_ = 0;
    double real_ = 0.0;
    TextCurrency currency_{};

    friend class Text;
};

// 서식 인자 하나다. name은 원문의 {Name}이고 Format 호출 동안만 빌린다(노드가 복사한다).
struct TextArgument {
    StringView name;
    TextArgumentValue value;
};

struct TextCreateLimits {
    usize maxSourceBytes = 1024 * 1024;
    uint32 maxArguments = MaxTextArguments;
};

struct TextResolveLimits {
    usize maxOutputBytes = 1024 * 1024;
    uint32 maxDepth = 64;
    uint64 maxWork = 8 * 1024 * 1024;
};

// 저장할 수 있는 Text 형태다(리플렉션 B9l — Docs/Design/ReflectionExtensions.ko.md 13절). 비어
// 있음·Invariant·Localized·CodeLiteral인 잎 문구이고, 조합 문구(Format·숫자·대소문자 이력)는
// Localization/TextHistory.h가 이력째 싣는다. 값은 Serialization TextWireForm의 형태 byte와
// 같다(ObjectRuntime codec이 옮긴다).
enum class TextPersistentForm : uint8 {
    Empty = 0,
    Invariant = 1,
    Localized = 2,
    // 코드 문구(Loc) 참조다. 키로 저장하고 읽을 때 지금 원문을 찾는다(Docs/Design/Localization
    // 4.9절 — 코드에서 원문을 고치면 에셋에 저장된 값도 새 원문을 보인다).
    CodeLiteral = 3
};

// Text의 영속 형태 뷰다(TryGetPersistentForm의 출력). source는 그 Text 노드의 원문을 빌린다 — 뷰를
// 얻은 Text(또는 같은 노드를 공유하는 사본)가 살아 있는 동안만 유효하다. id·sourceRevision은
// Localized·CodeLiteral에서만 0이 아니고(CodeLiteral은 키에서 파생한 값 — 저장하지 않는다), key는
// CodeLiteral에서만 있다.
struct TextPersistentView {
    TextPersistentForm form = TextPersistentForm::Empty;
    StringView source{};
    TextId id{};
    uint64 sourceRevision = 0;
    StringView key{};
};

// 화면에 보일 문구다(UE FText 대응 — Docs/Design/Localization). 불변 문구 이력 DAG의 이동 전용
// 소유권이다. 이미 존재하는 노드만 참조하므로 cycle을 만들 수 없다.
//
// 메모리: 노드는 Localization의 문구 allocator(프로세스 수명, 여러 스레드에서 써도 됨 —
// Docs/Design/Localization 4.8절)에 만든다. 그래서 만들 때 allocator를 넘기지 않고, Clone이 노드를
// 공유해도 수명 걱정이 없다. 문구 allocator의 할당 실패는 Fatal이다.
//
// 스레드: 별도 래퍼의 읽기·Clone·Reset은 동시에 불러도 된다. 같은 래퍼의 변경은 동기화한다.
//
// 사용 예:
//   Text name = Text::FromValue(asset.Name());                 // 실행 중 값(번역 안 함)
//   Text line = Text::Format(pattern, {{"Name", name}, {"Count", 3}});
class ROCKS_LOCALIZATION_API Text {
public:
    Text() noexcept = default;
    Text(Text&&) noexcept;
    Text& operator=(Text&&) noexcept;
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    ~Text() noexcept;

    // 실행 중 값(사용자 입력, 파일 이름, 경로, 숫자 문자열)을 번역하지 않는 Text로 만든다. 모든
    // byte를 복사한다. 내부 NUL도 길이 기반으로 보존한다.
    // Fatal: value가 잘못된 UTF-8이거나 MaxTextSourceBytes를 넘으면(호출자가 검사할 계약이다 —
    // String은 언제나 유효 UTF-8이다).
    // 주의: 문자열 리터럴·고정 상수는 넘기지 않는다. 번역할 문구는 Loc, 번역하지 않는 고정 문구는
    // Invariant를 쓴다(Docs/Design/Localization 3.5절 LP3).
    static Text FromValue(StringView value) noexcept;

    // 번역 대상 문구다. id·sourceRevision은 0이 아니어야 하고 fallback은 번역이 없을 때 보이는
    // 원문이다. 오류: id나 sourceRevision이 0 InvalidArgument, fallback이 limits를 넘으면
    // CapacityExceeded, 잘못된 UTF-8은 그 검사 오류. 저장된 데이터를 읽는 경로(리플렉션 codec)가
    // 쓰므로 Result다.
    static Result<Text> Localized(TextId id, uint64 sourceRevision, StringView fallback,
                                  TextCreateLimits limits = {}) noexcept;

    // 리플렉션 메타데이터 문구(DisplayName·Help·Category — Docs/Design/Localization 6.2절)다.
    // 번역 대상이지만 서식이 아니다: 원문·번역을 글자 그대로 보인다(`{`가 든 도움말도 깨지지
    // 않는다). id는 MetadataTextId·CategoryTextId(Localization/MetadataTextId.h)로 만들고,
    // sourceRevision은 CodeTextSourceRevision(source)다(원문이 바뀌면 번역이 낡음이 된다). 저장하지
    // 않고(TryGetPersistentForm은 Unsupported — 키 보기는 ReadTextKeyPart로 id를 읽는다), Format의
    // pattern으로 쓰면 Format의 계약 위반이다(Text 인자로는 된다). 보통 노드(참조 계수)다. 에디터
    // 표시 조회(ObjectRuntime Object/EditorDisplayText.h)가 만든다. 오류: id가 0이거나 source가
    // 비면 InvalidArgument, MaxTextSourceBytes를 넘으면 CapacityExceeded, 잘못된 UTF-8은 그 검사
    // 오류, 할당 실패(시험 override)는 그 오류다.
    //
    // 사용 예:
    //   auto help = Text::Metadata(MetadataTextId(owner, field.id, MetadataTextKind::FieldHelp),
    //                              "Health when spawned.");
    static Result<Text> Metadata(TextId id, StringView source) noexcept;

    // 저장된 코드 문구 참조(영속 형태 CodeLiteral — Docs/Design/Localization 4.9절)로 Text를
    // 만든다. 지금 원문은 키로 찾는다: 이 프로세스가 이미 바꾼 Loc(같은 intern 노드 — 할당 없음),
    // 코드 문구 등록부(Localization/CodeTextRegistry.h), 둘 다 없으면 storedSource(저장 당시
    // 원문)를 쓰고 Error 로그를 남긴다(코드에서 지운 문구). 결과는 언제나 코드 문구라 다시 저장하면
    // CodeLiteral이다. 오류: key가 키 문법(IsValidTextKey) 밖이면 InvalidArgument, storedSource가
    // limits를 넘으면 CapacityExceeded, 잘못된 UTF-8은 그 검사 오류. 저장된 데이터를 읽는
    // 경로(리플렉션 codec)가 쓴다.
    //
    // 사용 예:
    //   auto text = Text::CodeLiteral("Item.DefaultName", "Unnamed Item");
    static Result<Text> CodeLiteral(StringView key, StringView storedSource,
                                    TextCreateLimits limits = {}) noexcept;

    // 스크립트 `Loc`의 패턴 Text다(Docs/Design/Localization 6.3절, ScriptRuntime 23.2절 b-D7). 코드
    // 문구·패턴 표지를 가진 보통 노드(참조 계수 — intern하지 않는다, 4.4절: 스크립트를 다시 읽을
    // 때마다 쌓이지 않는다)이고 영속 형태는 CodeLiteral(키 + 원문)이다. 원문은 스크립트가 가진 지금
    // 원문이다(intern·등록부를 보지 않는다). Format의 pattern으로 쓰고 Clone으로 나눠 준다. 오류:
    // key가 키 문법(IsValidTextKey) 밖이거나 source가 비었거나 NUL이 있거나 MaxTextLiteralBytes를
    // 넘거나 서식 문법 오류면 InvalidArgument, 잘못된 UTF-8은 그 검사 오류, 할당 실패(시험
    // override)는 그 오류다.
    //
    // 사용 예:
    //   auto pattern = Text::ScriptCode("Hud.Hp", "HP {Current}/{Max}");
    //   Text line = Text::Format(pattern.Value(), {{"Current", 10}, {"Max", 20}});
    static Result<Text> ScriptCode(StringView key, StringView source) noexcept;

    // 코드 문구를 키로 찾는다(스크립트 `Text.Find` — ScriptRuntime 23.2절 b-D8). 이 프로세스가 바꾼
    // C++ `Loc`이면 그 intern 노드(할당 없음), 아니면 코드 문구
    // 등록부(Localization/CodeTextRegistry.h)의 지금 원문으로 만든 보통 노드다. 실행 중 문자열
    // 조회라 로그를 남기지 않고 놓친 키를 기록하지 않는다(CodeLiteral의 한 번 알림과 섞이지 않게).
    // 오류: key가 키 문법 밖이면 InvalidArgument, 둘 다 없으면 NotFound, 할당 실패(시험 override)는
    // 그 오류다.
    //
    // 사용 예:
    //   if (auto found = Text::FindCodeText("Menu.Quit"); found) { label = Move(found.Value()); }
    static Result<Text> FindCodeText(StringView key) noexcept;

    // locale 독립 ASCII 10진수다. 언어별 숫자 표기는 Format 인자로 넘긴 숫자에서 한다.
    static Text Integer(int64 value) noexcept;

    // pattern의 인자 자리(Localization/TextPattern.h 문법 — {Name}, {Count, plural, ...} 등)에
    // arguments를 넣은 Text다. pattern과 Text 인자는 공유 보존한다(복사 없음). 이름은 PascalCase
    // [A-Z][A-Za-z0-9]*, MaxTextArgumentNameBytes 이하, 중복 금지다. 인자 이름 집합은 pattern
    // 원문의 인자 이름 집합과 같아야 하고, 숫자 자리(number·plural·selectordinal)에는 숫자를,
    // date·time에는 DateTime(UTC)이나 TextWallClock을, duration에는 TimeSpan을, number의
    // currency에는 TextCurrency를, select에는 Text를 넘긴다(Docs/Design/Localization 4.6절). 언어가
    // 바뀌면 같은 이력을 다시 푼다. pattern은 원문을 가진 Text여야 한다(Loc·Localized는 늘
    // 서식으로, Invariant·FromValue는 pattern으로 쓸 때만 서식으로 읽는다). 계약 위반은
    // pattern이 비어 있거나 원문 Text가 아님, 인자 이름 규칙 위반·중복, Text 인자가 비어 있음,
    // 인자가 MaxTextArguments를 넘음, 그리고 pattern이 코드 문구(Loc·Invariant·FromValue)일 때의
    // 문법 오류·인자 불일치다. Release가 아닌 구성은 Fatal이다. Release는 Error 로그를 남기고
    // 계속한다(문구 때문에 프로그램이 끝나지 않게): 남는 인자는 빼고, 빈 Text 인자는 빈 글자로
    // 넣고, 빈 pattern은 빈 Text, 그 밖은 pattern 그대로다. 소스에서 미리 찾는 것은 text-check다.
    // pattern이 데이터(에셋 문구 — Localized)이면 문법 오류·인자
    // 불일치는 Error 로그와 pattern 그대로의 Text다(화면에 {Name}이 보여 문제가 숨지 않는다).
    //
    // 사용 예:
    //   Text line = Text::Format(pattern, {{"Name", playerName}, {"Score", 120}});
    static Text Format(const Text& pattern, Span<const TextArgument> arguments) noexcept;

    // 중괄호 목록을 그대로 받는다(배열 크기를 목록에서 추론한다 — 표준 initializer_list를 쓰지
    // 않는다).
    template <usize Count>
    static Text Format(const Text& pattern, const TextArgument (&arguments)[Count]) noexcept {
        return Format(pattern, Span<const TextArgument>(arguments, Count));
    }

    // 이 문구를 대문자·소문자로 보이는 Text다(Docs/Design/Localization 5.10절 — UE FText::ToUpper·
    // ToLower). 언어가 바뀌면 원본을 다시 풀고 그 언어의 규칙으로 바꾼다(tr의 i → İ). 원본 노드를
    // 공유한다. 평문에만 쓴다: 푼 결과 전체를 바꾸므로 리치 텍스트 태그도 바뀐다. 레이블의 양식이면
    // 문구를 바꾸지 말고 ui::TextTransformPolicy를 쓴다. Format의 인자로 쓸 수 있고 pattern으로
    // 쓰면 Fatal이다. 빈 Text와 원문이 빈 Invariant는 그 사본이다. 실패하지 않는다(할당 실패는
    // Fatal).
    //
    // 사용 예:
    //   const Text quests = Loc("Hud.Quests", "Quests");
    //   Text heading = quests.ToUpper();  // en "QUESTS"
    Text ToUpper() const noexcept;
    Text ToLower() const noexcept;

    // 같은 노드를 공유하는 사본이다(할당 없음). 비어 있는 Text의 사본은 비어 있다. 참조 수(64비트)
    // 넘침은 Fatal이다. 노드가 프로세스 수명 문구 allocator에 있으므로 사본이 원본보다 오래 살아도
    // 된다(지금 없어진 DeepClone 자리 — Docs/Design/Localization 4.7절).
    Text Clone() const noexcept;
    void Reset() noexcept;
    bool IsValid() const noexcept;

    // 저장할 수 있는 형태와 내용을 out에 둔다(리플렉션 B9l). 비어 있음(기본 생성·Reset)은 Empty,
    // Invariant·Localized는 그 형태와 원문·id·sourceRevision이다. 코드 문구(Loc과 CodeLiteral로
    // 읽은 값)는 CodeLiteral과 키·지금 원문·파생 id·revision이다. 조합 문구(Format·숫자·대소문자
    // 이력 — Localization/TextHistory.h의 WriteTextHistory로 싣는다)와 메타데이터 문구(Metadata —
    // 저장하지 않는다)는 Unsupported이고 out은 그대로다. 할당하지 않는다.
    // out.source는 이 Text의 노드를 빌린다(이 Text를 바꾸거나 해제하기 전까지 유효).
    //
    // 사용 예:
    //   TextPersistentView view;
    //   if (auto got = text.TryGetPersistentForm(view); got) { /* view.form·view.source를 쓴다 */ }
    Result<void> TryGetPersistentForm(TextPersistentView& out) const noexcept;

    // 해석하지 않은 바깥 노드의 원문 패턴이다(Docs/Design/Localization 9.2a절 — 해석이 실패한
    // 레이블이 `{Count}`가 보이는 원문을 셰이핑한다). Invariant·Localized·코드 문구는 그 원문,
    // Format은 그 pattern의 원문, 대소문자를 바꾼 문구는 그 원본의 것(바꾸지 않은 글자), 숫자
    // 이력과 빈 Text는 빈 값이다. 할당하지 않는다. 이 Text를 바꾸거나 해제하기 전까지 유효하다.
    //
    // 사용 예:
    //   auto shown = ResolveText(text, context);
    //   const StringView visible = shown ? shown.Value().value.View() : text.SourcePattern();
    StringView SourcePattern() const noexcept;

    // 보일 글자가 없는 Text인지 본다(빈 제목·라벨을 두지 않는 UI가 쓴다 — Docs/Design/
    // Localization 9.2b절 LZ2b3). 빈 Text(기본 생성·Reset)와 원문이 빈 Invariant(FromValue("")
    // 포함)는 참이다. 번역 대상(Localized·코드 문구)은 번역이 있을 수 있어, Format·숫자 이력은 푼
    // 결과를 모르므로 거짓이다. 대소문자를 바꾼 문구는 그 원본을 본다. 할당하지 않는다.
    //
    // 사용 예:
    //   if (!heading.IsEmpty()) { /* 묶음 제목을 둔다 */ }
    bool IsEmpty() const noexcept;

    // other와 이력 구조가 같은지 본다(값 같음 — Docs/Design/ChangeNotification.ko.md CN-D15, UE
    // FText::IdenticalTo의 깊은 비교와 같은 자리). 같은 노드를 공유하면 바로 같다. 아니면
    // 형태·원문 byte·ID·source revision을 비교하고, Format은 패턴과 인자(이름 byte·값)를 순서대로
    // 재귀 비교한다. 숫자 인자는 종류(정수·부호 없는 정수·실수)와 값(실수는 비트)도 같아야 한다
    // (저장 이력과 같은 기준). 둘 다 비어 있으면 같고 하나만 비어 있으면 다르다. 같은 원문을 가진
    // Invariant와 Localized는 다르다(저장 형태가 다르다). 패턴 표지도 비교한다(같은 id·원문의
    // 메타데이터와 에셋 Localized는 다르다). limits.maxDepth(root = 1)나 limits.maxWork(노드 방문
    // + 비교 byte)를 넘으면, 그리고 maxDepth가 64를 넘으면 다르다로 본다(보수적 — 같은데 다르다고
    // 하면 한 번 더 알릴 뿐이다). 할당하지 않는다.
    //
    // 사용 예:
    //   if (!current.IsIdentical(next)) { /* 바뀌었다 */ }
    bool IsIdentical(const Text& other, TextResolveLimits limits = {}) const noexcept;

private:
    explicit Text(detail::TextNode* node) noexcept : node_(node) {
    }

    // 코드 문구 보통 노드(코드 문구·패턴 표지, 키에서 파생한 id·revision)다. key·source는 검사를
    // 마친 값이다. 실패는 할당 오류다.
    static Result<Text> NewCodeText(StringView key, StringView source) noexcept;

    // 이 문구를 원본으로 가진 대소문자 노드다.
    Text MapCase(bool upperCase) const noexcept;

    detail::TextNode* node_ = nullptr;
    friend class detail::TextResolver;
    friend class detail::TextInterner;
    friend class detail::TextKeyCollector;
    friend class detail::TextHistoryCodec;
};

struct TextResolveDiagnostics {
    uint64 missingTranslations = 0;
    uint64 staleTranslations = 0;
    // 값이 없는 인자 자리 수다(그 자리 원문 {Name}이 그대로 보인다 — 인자 없이 쓴 서식 문구 등).
    uint64 missingArguments = 0;
    // 문법이 틀려 원문으로 대신한 번역 수다(들어오는 문 — 7.9절 — 을 거치지 않은 번역).
    uint64 invalidTranslations = 0;
    // 고른 번역이 확정 전(CatalogEntry::unaccepted — 미리보기에만 보이는 번역, 7.8절)인 방문
    // 수다. 문법이 틀려 원문으로 대신해도 센다(invalidTranslations와 함께).
    uint64 unacceptedTranslations = 0;
};

// 해석 결과다. value는 문구 allocator의 String이다.
struct ResolvedText {
    ROCKS_LOCALIZATION_API ResolvedText() noexcept;
    ResolvedText(ResolvedText&&) noexcept = default;
    ResolvedText& operator=(ResolvedText&&) noexcept = default;
    ResolvedText(const ResolvedText&) = delete;
    ResolvedText& operator=(const ResolvedText&) = delete;

    String value;
    TextResolveDiagnostics diagnostics;
};

// 해석(ResolveText)은 Localization/TextContext.h에 있다(문맥 snapshot을 받는다).

} // namespace rocks
