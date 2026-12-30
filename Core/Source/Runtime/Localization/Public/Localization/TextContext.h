#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Catalog.h>
#include <Localization/CultureRules.h>
#include <Localization/Text.h>

// 해석 문맥이다(Docs/Design/Localization 5.6·8.3절): 언어 태그·언어 사슬의 catalog·revision을 묶은
// 불변 snapshot, 그것을 주는 공급자 interface, 원문 언어 공급자.
namespace rocks {

// CultureTag.h가 이 파일을 include하므로 앞 선언만 한다(Create를 부르는 쪽이 CultureTag.h를
// include한다).
class CultureTag;

namespace detail {
struct TextContextData;
class TextResolver;
} // namespace detail

// 언어 사슬의 최대 단계 수다(예 zh-Hant-TW → zh-Hant → 원문은 둘).
inline constexpr usize MaxTextCultureChain = 8;

// 원문 언어 문맥(TextContextSnapshot::Source)의 revision이다. 새로 만든 문맥은 2부터 받는다.
inline constexpr uint64 SourceTextContextRevision = 1;

// 원문 언어의 태그다(문구의 원문이 쓰인 언어 — 원문 문맥의 Culture()이고 원문 언어 폴더 이름이다).
inline constexpr StringView SourceTextCulture = "en";

// pseudo 언어가 Localized 문구 끝(] 앞)에 채우는 ! 의 수다: 원문 코드포인트 수의 이 백분율(올림 —
// 8.5절, 번역이 길어지는 만큼 레이아웃 넘침을 미리 보이려고).
inline constexpr usize PseudoExpansionPercent = 30;

// 해석이 맞는 번역을 찾지 못한 문구 하나다(Docs/Design/Localization 8.7절).
struct TextTranslationMiss {
    TextId id;
    // 코드 문구(Loc)의 키다. 에셋 문구는 비어 있다. 알림을 받는 동안만 유효하다.
    StringView key;
    // 사슬 어느 단계에 같은 TextId가 있었으나 원문 revision이 달랐으면 참(낡은 번역), 어디에도
    // 없었으면 거짓(없는 번역)이다.
    bool stale = false;
};

// 해석이 번역을 찾지 못할 때마다 알림을 받는 쪽이다(8.7절 — TextService가 진단 로그와 Trace
// 카운터에 쓴다). 문맥에 붙여 두면(TextContextSnapshot::Create) 그 문맥으로 푸는 모든 해석이
// 부른다. 빈 사슬(원문 언어)과 맞는 번역을 찾은 문구는 부르지 않는다.
//
// - 여러 스레드의 해석이 동시에 부른다(구현이 스스로 동기화한다).
// - 해석을 붙잡고 있으므로 짧게 끝내고, 안에서 ResolveText를 다시 부르지 않는다.
// - 실패를 돌려주지 않는다 — 진단이 해석을 실패시키지 않는다.
// - 번역을 고를 때 부르므로 그 뒤 해석 전체가 한도 등으로 실패해도 알림은 이미 갔다.
// - 수명: 문맥이 SharedPtr로 공유해 쥐므로 공급자보다 오래 살아도 된다.
//
// 사용 예:
//   class MissCounter final : public TextTranslationObserver {
//       void OnTranslationMissing(const TextTranslationMiss& miss) noexcept override { ... }
//   };
class ROCKS_LOCALIZATION_API TextTranslationObserver {
public:
    virtual ~TextTranslationObserver() noexcept;

    virtual void OnTranslationMissing(const TextTranslationMiss& miss) noexcept = 0;

protected:
    TextTranslationObserver() noexcept = default;
    TextTranslationObserver(const TextTranslationObserver&) = delete;
    TextTranslationObserver& operator=(const TextTranslationObserver&) = delete;
};

// 해석에 쓸 상태 한 묶음이다: 언어 사슬 순서의 catalog와 revision. 불변 데이터의 공유 핸들이라
// 복사가 싸고(원자 참조 계수 하나, 실패하지 않는다) 여러 스레드에서 같이 읽어도 된다. 같은 핸들
// 객체를 여러 스레드가 동시에 바꾸지는 않는다(보통 값 타입처럼).
//
// 기본 생성은 무효다(IsValid 거짓, revision 0). 무효 문맥으로 ResolveText를 부르면
// InvalidArgument다 — 원문이 필요하면 Source()를 쓴다.
//
// 사용 예:
//   const CatalogSnapshot chain[] = {Move(koKr), Move(ko)};
//   auto context = TextContextSnapshot::Create(koKrTag, Span<const CatalogSnapshot>(chain));
//   auto shown = ResolveText(label, context.Value());
class ROCKS_LOCALIZATION_API TextContextSnapshot {
public:
    // 무효 문맥이다. explicit이라 {}로 넘기는 일(옛 ResolveText(text, {}))은 컴파일 오류다.
    explicit TextContextSnapshot() noexcept = default;
    TextContextSnapshot(const TextContextSnapshot& other) noexcept;
    TextContextSnapshot& operator=(const TextContextSnapshot& other) noexcept;
    TextContextSnapshot(TextContextSnapshot&& other) noexcept;
    TextContextSnapshot& operator=(TextContextSnapshot&& other) noexcept;
    ~TextContextSnapshot() noexcept;

    // culture(이 문맥이 보이는 언어 — 사슬의 폴더가 아니라 요청한 태그다. 글꼴 언어·서식이 따른다,
    // Docs/Design/Localization 9.3절 LZ3f1)와 chain(앞이 먼저 보는 언어)을 붙잡은 새 문맥이다.
    // 입력 snapshot은 이 호출 동안만 빌리고 문맥이 각각 Clone해 쥔다. revision은 프로세스 전역
    // 계수에서 새로 받는다(게시마다 새 문맥을 만든다 — 같은 값이 두 번 나오지 않는다). 빈 chain은
    // 원문 언어다. observer가 있으면 문맥이 공유해 쥐고 이 문맥의 해석이 못 찾은 번역마다
    // 부른다(비어 있으면 알리지 않는다). culture가 pseudo 언어(IsPseudoCulture — pseudo·en-XA)면
    // pseudo 문맥이다(IsPseudo — 해석이 Localized 글자를 바꾼다, 8.5절). 오류: 빈 culture, chain이
    // MaxTextCultureChain보다 길거나 무효 catalog가 있음, pseudo인데 chain이 있음 InvalidArgument,
    // 출시 빌드(IsReleaseBuild)의 pseudo Unsupported, catalog Clone 실패는 그 오류, 문구 allocator
    // 실패는 그 오류(기본 allocator면 Fatal — 4.8절), 규칙 찾기의 그 밖의 오류(CapacityExceeded
    // 등)는 그 오류다. 숫자·복수형 규칙(Rules)은 여기서 한 번 정한다: CLDR 숫자 데이터가 없는
    // 언어와 likely subtags 표에 없는 언어도 성공하고 UsesRootNumbers가 참이다(Rules 설명).
    static Result<TextContextSnapshot>
    Create(const CultureTag& culture, Span<const CatalogSnapshot> chain,
           SharedPtr<TextTranslationObserver> observer = {}) noexcept;

    // 서식 언어(숫자·날짜·통화 표기)를 화면 언어와 따로 준 문맥이다(8.8절 LZ10a — UE
    // SetCurrentLocale). 번역·복수형·조사·글꼴은 culture, 표기는 formatCulture를 따른다. 빈
    // formatCulture는 위 Create와 같다. 나머지 인자와 오류도 위와 같고, 여기에 pseudo
    // formatCulture의 InvalidArgument(표기가 없는 태그)가 더해진다. culture는 pseudo여도 된다.
    //
    // 사용 예(영어 문장에 독일 표기 — "1.234,5"):
    //   auto context = TextContextSnapshot::Create(enTag, deTag, Span<const CatalogSnapshot>(),
    //                                              nullptr);
    static Result<TextContextSnapshot> Create(const CultureTag& culture,
                                              const CultureTag& formatCulture,
                                              Span<const CatalogSnapshot> chain,
                                              SharedPtr<TextTranslationObserver> observer) noexcept;

    // 원문 언어 문맥이다(빈 chain, culture SourceTextCulture, revision SourceTextContextRevision).
    // 정적 저장소의 프로세스 수명 객체라 할당하지 않고 늘 같은 문맥이다.
    static TextContextSnapshot Source() noexcept;

    // Create·Source로 만든 문맥이면 참이다(기본 생성·옮긴 뒤의 원본은 거짓).
    bool IsValid() const noexcept;
    // 언어 사슬 순서의 catalog다(원문 언어는 비어 있다). 이 문맥이 살아 있는 동안 유효하다.
    Span<const CatalogSnapshot> Chain() const noexcept;
    // 이 문맥의 revision이다(8.3절 — UI가 다시 풀지 정하는 기준). 무효면 0이다.
    uint64 Revision() const noexcept;
    // 이 문맥의 언어 태그(정규화 표기)다. 무효면 빈 뷰다. 이 문맥이 살아 있는 동안 유효하다.
    StringView Culture() const noexcept;
    // 서식 언어의 태그(정규화 표기)다(8.8절). 따로 고르지 않았으면 Culture()와 같고, 고르지 않은
    // pseudo 문맥은 SourceTextCulture다. 무효면 빈 뷰다. 이 문맥이 살아 있는 동안 유효하다.
    StringView FormatCulture() const noexcept;
    // pseudo 언어 문맥이면 참이다(8.5절). 무효면 거짓이다.
    bool IsPseudo() const noexcept;
    // 이 문맥의 숫자 표기·복수형 규칙이다(Docs/Design/Localization 5.6절 "LZ4b 구현 규칙" —
    // Create가 한 번 정한다):
    // - CLDR에 있는 언어는 CultureRules::Find(culture)의 규칙이다.
    // - CLDR 숫자 데이터가 없는 언어(modern 밖 — mt)는 CultureRules::FindWithRootNumbers(culture)다
    //   (숫자는 root 표기, 복수형은 그 언어 규칙).
    // - likely subtags 표에 없는 언어는 CultureRules::Root()다.
    // - pseudo 문맥은 원문 언어(SourceTextCulture) 규칙이다(숫자는 바꾸지 않는다).
    // - 서식 언어를 따로 골랐으면 표기만 그 언어의 것이다(CultureRules::WithFormatsOf).
    // 원문 언어(Source())는 늘 en 규칙이다(없으면 Fatal). 무효면 Root()다. 값으로 돌려준다(색인
    // 셋 — 복사가 싸고 문맥 수명과 무관하다).
    // 예: Create(CultureTag::Parse("ru").Value(),
    // {}).Value().Rules().Cardinal(TextNumber::Signed(5))
    //     == PluralCategory::Many.
    CultureRules Rules() const noexcept;
    // 서식 언어에 CLDR 숫자 데이터가 없어 Rules()의 숫자가 root 표기인 문맥이면 참이다(위 둘째·셋째
    // 경우 — 원문 언어의 다른 문자 체계 en-Dsrt도 그렇다). TextService가 그 culture 태그를 처음
    // 게시할 때 경고한다. 무효·pseudo·원문 문맥은 거짓이다.
    // 예: Create(CultureTag::Parse("mt").Value(), {}).Value().UsesRootNumbers()는 참.
    bool UsesRootNumbers() const noexcept;

private:
    explicit TextContextSnapshot(detail::TextContextData* data) noexcept : data_(data) {
    }

    detail::TextContextData* data_ = nullptr;
    friend class detail::TextResolver;
};

// text를 context의 언어로 푼 문자열과 진단이다(5.6절).
//
// - 번역: Localized 노드마다 사슬 앞에서부터 보며 같은 TextId이고 sourceRevision이 맞는 첫 번역을
//   쓴다. 맞는 번역이 없으면 원문이다. 어느 단계에 같은 TextId가 있었으면 staleTranslations,
//   없었으면 missingTranslations를 방문 횟수대로 센다. 문맥에 관찰자가 있으면 그때마다
//   알린다(방문마다 — 거르기는 관찰자 몫). 빈 사슬(원문 언어)은 찾지 않고 세지도 알리지도 않는다.
// - 읽기: Localized(코드·에셋 문구)와 그 번역은 서식 문법(Localization/TextPattern.h)으로 읽는다 —
//   인자가 없어도 그렇다('{' 는 { ). Invariant·FromValue·Integer는 글자 그대로다. 숫자 인자는
//   context.Rules().FormatNumber(실수는 소수 3자리까지), plural은 Cardinal, selectordinal은
//   Ordinal로 고른다(5.6절 "LZ4b 구현 규칙" — =N은 범주보다 먼저이고 보이는 값이 정수일 때만
//   맞는다). josa는 인자 값의 끝소리로 고른다(5.4절 "LZ4c 구현 규칙" — Text는 푼 결과의 끝
//   한글·숫자 글자, 숫자는 보이는 값의 한국어 읽기, 정할 수 없으면 을(를)·(으)로처럼 두 형태;
//   판정용 풀이는 진단에 세지 않고 관찰자에 알리지 않는다). 번역의 문법이 틀리면 원문으로 대신하고
//   invalidTranslations를 센다. 값이 없는 인자 자리는 원문 그대로 두고 missingArguments를 센다.
//   삽입 인자의 결과는 다시 파싱하지 않는다.
// - pseudo 문맥(IsPseudo — 8.5절): Localized 노드마다 원문의 글자 조각(서식 자리 밖)의 영문자
//   16자를 악센트 글자로 바꾸고(리치 텍스트 태그·엔티티·링크 주소·URL은 그대로), 앞에 [ 를(첫 줄
//   Markdown 블록 표지 뒤), 끝에 원문 코드포인트의 PseudoExpansionPercent%(올림)만큼 ! 와 ] 를
//   붙인다. 인자 값·숫자·Invariant·FromValue·Integer는 바꾸지 않고, 인자로 들어간 Localized는
//   따로 감싼다(중첩). 빈 원문은 빈 결과다. 예: Loc("K", "Save {Name}")에 Name = FromValue("a.txt")
//   → "[Sàvé a.txt!!!!]".
// - 결과 String은 문구 allocator에 있고 입력·문맥과 독립 소유다. 실패는 부분 결과를 돌려주지
//   않는다.
// - 한도: maxDepth는 root=1, pattern·인자 방문마다 +1이다. work는 노드 방문·원문/패턴 byte 검사·
//   출력 byte·catalog 항목/인자 후보 방문·인자 이름 비교 byte를 누적한다. output은 각 중간·최종
//   String의 payload 한도다.
//
// 오류: 빈 text, 무효 context, maxDepth 64 초과는 InvalidArgument, 한도 초과는 CapacityExceeded,
// 진단 계수 넘침은 Overflow, 문구 allocator 실패는 그 오류(기본 allocator면 Fatal).
//
// 사용 예:
//   auto shown = ResolveText(label, provider.Acquire());
//   if (shown) { Draw(shown.Value().value.View()); }
ROCKS_LOCALIZATION_API Result<ResolvedText> ResolveText(const Text& text,
                                                        const TextContextSnapshot& context,
                                                        TextResolveLimits limits = {}) noexcept;

// 해석 문맥을 주는 쪽이다(8.3절). UI(Application·창)는 이 interface만 받아 TextService(TextCatalog
// 모듈)를 직접 알지 않는다. 구현: TextService(LZ3), 시험·도구는 SourceTextContextProvider나 자기
// 구현.
class ROCKS_LOCALIZATION_API TextContextProvider {
public:
    virtual ~TextContextProvider() noexcept;

    // 해석에 쓸 현재 문맥이다. 늘 유효한 snapshot을 돌려준다. 여러 스레드에서 불러도 된다.
    virtual TextContextSnapshot Acquire() const noexcept = 0;

    // 문맥이 바뀌면(언어 전환, 같은 언어의 catalog 재게시) 게임 스레드에서 새 revision으로
    // 부른다. 등록·제거도 게임 스레드에서 한다. delegate는 공급자가 소유하고 공급자와 함께
    // 사라지므로 등록한 쪽은 공급자보다 먼저 Remove한다(공급자가 먼저 사라지면 handle을 버린다).
    virtual MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept = 0;

protected:
    TextContextProvider() noexcept = default;
    TextContextProvider(const TextContextProvider&) = delete;
    TextContextProvider& operator=(const TextContextProvider&) = delete;
};

// 원문 언어 공급자다(시험·도구 — UiFramework 시험이 TextCatalog 없이 돈다). Acquire는
// TextContextSnapshot::Source()이고 문맥이 바뀌지 않으므로 알림은 오지 않는다. 등록 delegate는
// 기본 문구 allocator를 쓴다.
//
// 사용 예:
//   SourceTextContextProvider source;
//   application.SetTextContextProvider(&source);
class ROCKS_LOCALIZATION_API SourceTextContextProvider final : public TextContextProvider {
public:
    SourceTextContextProvider() noexcept;
    ~SourceTextContextProvider() noexcept override;

    TextContextSnapshot Acquire() const noexcept override;
    MulticastDelegate<void(uint64)>& OnTextRevisionChanged() noexcept override;

private:
    MulticastDelegate<void(uint64)> changed_;
};

// 공급자를 건 적 없는 호스트(ui::Application 등)가 쓰는 프로세스 기본 공급자를 설치한다
// (Docs/Design/Localization 9.2a절 — LogInstallScope와 같은 꼴). 중첩하면 안쪽이 이기고, 끝나면 앞
// 값으로 되돌린다. nullptr로 덮으면 "공급자 없음"이다(그 상태를 시험할 때). 범위는 안쪽부터 닫혀야
// 한다(어기면 Fatal). provider는 범위보다 오래 살아야 한다. 설치·해제는 게임 스레드에서 한다.
//
// 사용 예(시험 실행기, 엔진 부트):
//   SourceTextContextProvider source;
//   TextContextProviderScope installed(&source);
class ROCKS_LOCALIZATION_API TextContextProviderScope {
public:
    explicit TextContextProviderScope(TextContextProvider* provider) noexcept;
    ~TextContextProviderScope() noexcept;
    TextContextProviderScope(const TextContextProviderScope&) = delete;
    TextContextProviderScope& operator=(const TextContextProviderScope&) = delete;

private:
    TextContextProvider* installed_;
    TextContextProvider* previous_;
};

// 지금 설치된 기본 공급자다(없으면 nullptr). 게임 스레드에서 부른다. 돌려받은 포인터는 그것을
// 설치한 범위가 닫힐 때까지만 유효하다 — 쥐어 두지 말고 쓸 때마다 다시 묻는다(Application은
// 프레임마다 묻는다).
ROCKS_LOCALIZATION_API TextContextProvider* DefaultTextContextProvider() noexcept;

// 기본 공급자의 지금 문맥이다. 공급자가 없으면(도구·시험) 원문 문맥이다. 늘 유효하다. 창에 속한
// 글은 그 창의 공급자를 쓴다 — 이것은 창 없이 목록을 만드는 코드용이다. 게임 스레드에서 부른다.
//
// 사용 예:
//   auto shown = ResolveText(label, CurrentTextContext());
ROCKS_LOCALIZATION_API TextContextSnapshot CurrentTextContext() noexcept;

} // namespace rocks
