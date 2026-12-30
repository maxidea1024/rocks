#pragma once

#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <Localization/TextPattern.h>
#include <Core/Containers/Array.h>

namespace rocks::detail {

enum class TextKind : uint8 {
    Invariant,
    Localized,
    Format,
    // Text::Integer의 locale 독립 ASCII 10진 표기다(해석은 Invariant와 같고, 저장은 잎 형태가
    // 아니라 이력으로 한다 — TextHistory.h).
    Integer,
    // Format에 넘긴 숫자 인자다(정수·실수). 해석이 언어 규칙으로 표기하고 복수형을 고른다. source는
    // locale 독립 10진 표기다(비교·진단용).
    Number,
    // Format에 넘긴 날짜·시각 인자다(5.7절). signedValue가 tick이고, wallClock이 거짓이면 UTC라
    // 해석이 지역 시각으로 바꾼다. source는 비어 있다.
    DateTime,
    // Format에 넘긴 기간 인자다(5.8절). signedValue가 TimeSpan tick이다. source는 비어 있다.
    Duration,
    // Format에 넘긴 금액 인자다(5.8절). currency가 값이다. source는 비어 있다.
    Currency,
    // 대소문자를 바꾼 문구다(Text::ToUpper·ToLower — 5.10절). pattern이 원본이고 upperCase가
    // 방향이다. source는 비어 있다.
    CaseMap
};

// 숫자 인자의 값 종류다.
enum class TextNumberKind : uint8 {
    Signed,
    Unsigned,
    Real
};

// 서식 원문의 인자 하나다(intern 노드가 미리 모아 둔다 — name은 그 노드 원문을 가리킨다).
struct TextPatternArgument {
    StringView name;
    TextArgumentUse use = TextArgumentUse::Any;
};

struct TextArgumentData {
    explicit TextArgumentData(Allocator& allocator) noexcept : name(allocator) {
    }

    TextArgumentData(TextArgumentData&&) noexcept = default;
    TextArgumentData& operator=(TextArgumentData&&) noexcept = default;
    String name;
    TextNode* value = nullptr;
};

// raw child pointer는 이 노드가 각각 한 reference를 소유한다. 소멸자는 child를 재귀 해제하지
// 않는다. references=0이 된 노드만 cleanupNext에 연결해 할당 없는 반복 해제에 사용한다.
struct TextNode {
    TextNode(Allocator& owner, TextKind value) noexcept
        : allocator(&owner), kind(value), key(owner), source(owner), arguments(owner),
          patternArguments(owner) {
    }

    Allocator* allocator;
    platform::Mutex gate;
    uint64 references = 1;
    TextNode* cleanupNext = nullptr;
    TextKind kind;
    // intern 노드(코드 문구 — Loc·Invariant, Docs/Design/Localization 4.4절)다. 게시 전에 정하고
    // 바뀌지 않는다. intern 노드는 참조 계수를 쓰지 않고 해제하지 않는다(프로세스 끝까지 산다).
    bool interned = false;
    // 서식 문구다(Localized — 해석이 원문·번역을 서식 문법으로 읽는다). Invariant·숫자는 거짓이다.
    bool patternSyntax = false;
    // 코드 문구(Loc의 intern 노드와 CodeLiteral로 읽은 노드)다. 영속 형태가 CodeLiteral이다(4.9절).
    bool codeLiteral = false;
    // 코드 문구의 키다(intern한 Loc 노드만 — Invariant와 다른 노드는 비어 있다).
    String key;
    String source;
    TextId id;
    uint64 sourceRevision = 0;
    // Format의 pattern이나 CaseMap의 원본이다.
    TextNode* pattern = nullptr;
    // CaseMap이 대문자로 바꾸는지다(거짓이면 소문자).
    bool upperCase = false;
    Array<TextArgumentData> arguments;
    // 숫자 인자의 값이다(Number). 언어 규칙의 표기와 복수형이 쓴다.
    TextNumberKind numberKind = TextNumberKind::Signed;
    int64 signedValue = 0;
    uint64 unsignedValue = 0;
    double realValue = 0.0;
    // 날짜·시각 인자(DateTime)가 이미 벽시계 시각이다(TextWallClock).
    bool wallClock = false;
    // 금액 인자(Currency)의 값이다.
    TextCurrency currency;
    // intern한 Localized 노드의 서식 인자 목록이다(Format 대조가 원문을 다시 읽지 않게).
    Array<TextPatternArgument> patternArguments;
};

// catalog 항목 하나의 revision과 번역 묶음 안 위치다(CatalogData::ids와 같은 순서).
// length의 위 한 비트는 확정 전 표시(CatalogEntry::unaccepted)다 — 항목이 백만 개까지라 slot을
// 16 byte로 둔다.
struct CatalogSlot {
    uint64 sourceRevision = 0;
    uint32 offset = 0;
    uint32 length : 31 = 0;
    uint32 unaccepted : 1 = 0;
};

static_assert(MaxCatalogBytes <= NumericLimits<uint32>::Max() / 2,
              "Catalog slot offsets and lengths must address every translation byte");
static_assert(sizeof(CatalogSlot) == 16, "Catalog slots stay two words");

// 불변 catalog 데이터다(Docs/Design/Localization 7.6절). ids는 GuidLess 순으로 정렬했고 중복이
// 없다. slots[i]는 ids[i] 번역의 revision과 translations 안 byte 범위다.
struct CatalogData {
    explicit CatalogData(Allocator& owner) noexcept
        : allocator(&owner), culture(owner), ids(owner), slots(owner), translations(owner) {
    }

    Allocator* allocator;
    platform::Mutex gate;
    uint64 references = 1;
    String culture;
    uint64 revision = 0;
    Array<TextId> ids;
    Array<CatalogSlot> slots;
    String translations;
};

// snapshot의 데이터를 모듈 안 코드(이진 catalog 쓰기 — CatalogBinary.cpp)가 읽는 통로다.
struct CatalogAccess {
    // invalid snapshot은 nullptr이다. 반환 pointer는 snapshot이 살아 있는 동안 유효하다.
    static const CatalogData* Data(const CatalogSnapshot& snapshot) noexcept {
        return snapshot.data_;
    }
};

// 해석 문맥의 데이터다(TextContext.cpp). 만든 뒤 바뀌지 않는다. 원문 문맥(immortal)은 참조
// 계수를 쓰지 않고 해제하지 않는다(프로세스 끝까지 산다).
struct TextContextData {
    explicit TextContextData(Allocator* owner) noexcept : allocator(owner) {
    }

    Allocator* allocator;
    uint64 references = 1;
    bool immortal = false;
    uint64 revision = 0;
    // 이 문맥이 보이는 언어다(Create가 받은 태그, 원문 문맥은 SourceTextCulture).
    CultureTag culture;
    // 표기를 정한 언어다(8.8절 — 따로 고르지 않았으면 culture, 그 pseudo 문맥은 SourceTextCulture).
    CultureTag formatCulture;
    // pseudo 언어 문맥이다(8.5절 — 사슬이 비어 있고 해석이 Localized 글자를 바꾼다).
    bool pseudo = false;
    // 숫자 표기·복수형 규칙이다(5.6절 "LZ4b 구현 규칙" — Create가 정한다. pseudo는 원문 언어 규칙).
    CultureRules rules = CultureRules::Root();
    // 서식 언어에 CLDR 숫자 데이터가 없어 rules의 숫자가 root 표기다(TextService가 경고한다).
    bool rootNumbers = false;
    usize count = 0;
    CatalogSnapshot chain[MaxTextCultureChain];
    // 못 찾은 번역을 알릴 쪽이다(8.7절 — 비어 있으면 알리지 않는다).
    SharedPtr<TextTranslationObserver> observer;
};

// value가 보이는 값(FormatNumber와 같은 반올림)이 음이 아닌 정수(소수부가 모두 0 — -0 포함)이고
// uint64에 들면 참이고 integer에 그 값을 쓴다(서식 =N 비교 — 5.6절, CultureRules.cpp).
bool ShownTextNumberInteger(const TextNumber& value, uint64& integer) noexcept;

// josa가 보는 끝소리다(5.4절 "LZ4c 구현 규칙"). Other는 받침을 정할 수 없는 것(라틴 문자·기호·빈
// 값 등)이라 두 형태를 함께 쓴다.
enum class TextJosaSound : uint8 {
    Other,
    Consonant, // ㄹ이 아닌 받침
    Rieul,     // ㄹ 받침
    Vowel      // 받침 없음
};

// 낱 숫자(0–9)를 한국어로 읽은 끝소리다(TextJosa.cpp).
TextJosaSound TextJosaSoundOfDigit(uint8 digit) noexcept;

// 숫자가 없음을 나타내는 숫자 값이다(TextJosaSoundOfInteger의 lastNonZero 등).
inline constexpr uint8 TextJosaNoDigit = 0xFF;

// 정수를 한국어로 읽은 끝소리다. lastNonZero는 끝에서 가장 가까운 0 아닌 숫자(없으면 — 값 0 —
// TextJosaNoDigit), trailingZeros는 그 뒤 0의 수다(TextJosa.cpp).
TextJosaSound TextJosaSoundOfInteger(uint8 lastNonZero, usize trailingZeros) noexcept;

// 푼 글자의 끝소리다(공백·닫는 괄호·따옴표·보이지 않는 글자를 뒤에서 건너뛴다 — TextJosa.cpp).
TextJosaSound TextJosaSoundOfText(StringView shown) noexcept;

// 숫자 인자의 보이는 값(FormatNumber와 같은 반올림)을 한국어로 읽은 끝소리다(CultureRules.cpp).
TextJosaSound TextJosaSoundOfNumber(const TextNumber& value) noexcept;

// 기본 문구 allocator다(프로세스 수명, 실패는 Fatal). intern 노드는 시험 override와 무관하게 늘
// 여기에 만든다(프로세스 끝까지 살아야 하므로).
Allocator& DefaultTextAllocator() noexcept;

// 기본 문구 allocator에 있는 살아 있는 보통 객체(intern 아닌 노드·catalog) 수를 센다(누수 확인 —
// Docs/Design/Localization 4.8절). owner가 기본 문구 allocator가 아니면(시험 override) 세지 않는다.
void NoteTextObjectCreated(const Allocator& owner) noexcept;
void NoteTextObjectDestroyed(const Allocator& owner) noexcept;

// 이 프로세스가 intern한 Loc 노드를 키로 찾는다(없으면 nullptr — CodeLiteral 읽기가 쓴다).
TextNode* FindInternedCodeText(StringView key) noexcept;

// 코드 문구 등록부 조회 결과다(CodeTextRegistry.cpp).
struct CodeTextLookup {
    // 찾았다(원문은 out에 복사했다).
    bool found = false;
    // 못 찾았고 이 키를 처음 알린다(같은 키는 한 번만 — 로드마다 로그가 쌓이지 않게).
    bool firstMiss = false;
    // 등록부를 채운 적이 있다(아니면 원문 언어 데이터를 아직 읽지 않은 것이다 — 키가 없어도 지운
    // 문구라고 할 수 없다).
    bool loaded = false;
};

// 코드 문구 등록부에서 키의 원문을 찾아 out에 복사한다. recordMiss가 거짓이면 놓친 키를 기록하지
// 않는다(firstMiss도 거짓 — 실행 중 조회 Text::FindCodeText).
CodeTextLookup FindRegisteredCodeText(StringView key, String& out, bool recordMiss = true) noexcept;

// intern 표의 노드 수·리터럴 주소 항목 수다(TextIntern.cpp — 통계).
uint64 InternedTextNodeCount() noexcept;
uint64 InternedLiteralAddressCount() noexcept;
uint64 InternedLiteralAddressCapacity() noexcept;

// 호출 스레드의 문구 allocator다(Docs/Design/Localization 4.8절). 기본은 할당 실패를 Fatal로 바꾸는
// 프로세스 수명 allocator이고, 시험이 ScopedTextAllocatorOverride로 바꾼 동안은 그
// allocator다(실패를 돌려준다).
Allocator& CurrentTextAllocator() noexcept;

// 노드 하나(참조 1)를 지금 문구 allocator에 만든다. 기본 문구 allocator는 실패하면 Fatal이므로
// 실패는 시험이 ScopedTextAllocatorOverride로 바꾼 동안에만 돌아온다(아래 만들기 함수들도 같다).
Result<TextNode*> NewTextNode(TextKind kind) noexcept;
// 원문을 가진 노드다. source는 검사(UTF-8·한도)를 마친 값이다.
Result<TextNode*> NewTextSourceNode(TextKind kind, StringView source) noexcept;
// kind는 Integer(Text::Integer — ASCII 표기) 또는 Number(서식 숫자 인자)다.
Result<TextNode*> NewSignedTextNode(int64 value, TextKind kind) noexcept;
// 부호 없는 정수·실수의 서식 숫자 인자(Number)다.
Result<TextNode*> NewUnsignedTextNode(uint64 value) noexcept;
Result<TextNode*> NewRealTextNode(double value) noexcept;
// 날짜·시각 인자(DateTime)다. ticks는 DateTime 범위 안이다.
Result<TextNode*> NewDateTimeTextNode(int64 ticks, bool wallClock) noexcept;
// 기간 인자(Duration)와 금액 인자(Currency)다. ticks는 TimeSpan tick이라 모든 값이 맞다.
Result<TextNode*> NewDurationTextNode(int64 ticks) noexcept;
Result<TextNode*> NewCurrencyTextNode(const TextCurrency& amount) noexcept;
// source의 대소문자를 바꾼 문구(CaseMap)다. source의 참조를 하나 더한다.
Result<TextNode*> NewCaseMapTextNode(TextNode& source, bool upperCase) noexcept;

Result<void> RetainText(TextNode*) noexcept;
void ReleaseText(TextNode*) noexcept;
Result<void> RetainCatalog(CatalogData*) noexcept;
void ReleaseCatalog(CatalogData*) noexcept;
// Format의 pattern과 인자를 대조한다(Docs/Design/Localization 4.6절). provided는 인자마다 넘긴 값의
// 종류(Text·Number·DateTime·Duration·Currency)다. dropped는 인자마다 거짓으로 채워 넘긴다. 참이면
// dropped가 참인 인자를 뺀 나머지로 문구를 만들고, 거짓이면 호출자가 pattern 그대로를 돌려준다.
// 원문 Text가 아닌 pattern과, pattern이 코드 문구(intern 노드·Invariant·FromValue)일 때의 문법
// 오류·인자 불일치는 계약 위반이다: Stop이면 Fatal, Report면 Error 로그 뒤 남는 인자는 dropped,
// 그 밖은 거짓이다(4.6절 "LZ21b 구현 규칙"). 데이터(에셋 Localized)의 불일치는 늘 Error 로그와
// 거짓이다.
bool FormatArgumentsMatchPattern(const TextNode& pattern, Span<const TextArgument> arguments,
                                 Span<const TextArgumentUse> provided, Span<bool> dropped) noexcept;

// Text::Format의 계약 위반을 처리한다: Stop이면 Fatal(돌아오지 않는다), Report면 Error 로그를
// 남기고 돌아온다(TextContractOverride.h).
void ReportTextContract(const char* message) noexcept;

// 인자 이름 규칙(PascalCase [A-Z][A-Za-z0-9]*, MaxTextArgumentNameBytes 이하)이다.
bool IsArgumentName(StringView) noexcept;

} // namespace rocks::detail
