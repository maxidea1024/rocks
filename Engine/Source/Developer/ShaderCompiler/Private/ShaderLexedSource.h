#pragma once

#include "ShaderPreprocessorInternal.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Platform/Sync.h>
#include <ShaderCompiler/ShaderSourceCache.h>

// 나눈 원문이다(Docs/Design/ShaderSystem 16.10절 SSD123). 정규화한 원문 하나를 논리 줄과 토큰으로
// 한 번만 나눠 두고, 같은 파일을 읽는 모든 job의 전처리가 나눠 쓴다. 만든 뒤에는 바뀌지 않으므로
// 잠금 없이 읽는다. 전처리마다 다른 상태(#pragma once를 만났는지, 정의된 매크로)는 여기에 두지
// 않는다.
namespace rocks::shader::preprocess_detail {

// 이름 → 번호 표다. 번호는 표가 사는 동안 바뀌지 않고 1부터 센다(0은 번호 없음). 여러 스레드가
// 동시에 쓴다. 이름의 글은 표가 복사해 가진다(늦게 넣어 버려지는 원문을 빌리지 않는다).
class SymbolTable final {
public:
    explicit SymbolTable(Allocator& allocator) noexcept;

    SymbolTable(const SymbolTable&) = delete;
    SymbolTable& operator=(const SymbolTable&) = delete;

    // names[i]의 번호를 symbols[i]에 둔다. 없는 이름은 넣는다. 할당이 실패하면 false다.
    bool Intern(Span<const StringView> names, Span<uint32> symbols) noexcept;

    // 이름 하나의 번호다. 표에 없으면 0이다. 매크로의 이름은 정의할 때 모두 표에 들어가므로 0이면
    // 그 이름의 매크로는 없다.
    uint32 Find(StringView name) const noexcept;

    // 만들기가 실패했는가(할당).
    bool IsValid() const noexcept {
        return valid_;
    }

private:
    bool InternLocked(StringView name, uint32& symbol) noexcept;

    mutable platform::Mutex mutex_;
    TextArena arena_;
    HashMap<StringView, uint32> index_;
    uint32 count_ = 0;
    bool valid_ = false;
};

enum class DirectiveKind : uint8 {
    // 지시문이 아니다.
    None,
    Define,
    Undef,
    Include,
    IncludeNext,
    Pragma,
    If,
    Ifdef,
    Ifndef,
    Elif,
    Else,
    Endif,
    Error,
    // 빈 지시문과 모르는 지시문이다.
    Other
};

// 번호 없음(오류·갈래·정의가 없는 줄)이다.
inline constexpr uint32 NoLexedIndex = NumericLimits<uint32>::Max();

// 논리 줄의 토큰 하나다. 글은 줄의 글 안의 자리로 가리킨다.
struct LexedToken {
    uint32 offset = 0;
    uint32 bytes = 0;
    // 토큰 바로 앞 공백의 byte 수다.
    uint32 spaceBytes = 0;
    // 식별자의 이름 번호다. 식별자가 아니면 0이다.
    uint32 symbol = 0;
    // 줄의 첫 물리 줄에서 떨어진 줄 수다.
    uint32 lineOffset = 0;
    TokenKind kind = TokenKind::Other;
};

struct LexedLine {
    // 논리 줄의 글(줄 이음을 없애고 주석을 공백 하나로 바꿈)이다.
    StringView text;
    // Compact 꼴로 통째로 쓸 때의 글이다(지시문 줄은 비었다).
    StringView compact;
    uint32 firstLine = 0;
    uint32 firstToken = 0;
    uint32 tokenCount = 0;
    // LexedSource::names 안의 이 줄 식별자(겹치지 않음)다.
    uint32 firstName = 0;
    uint32 nameCount = 0;
    // 토큰 나누기의 오류(LexedSource::errors 색인)다. 전처리가 이 줄의 토큰을 처음 쓸 때 알린다.
    uint32 error = NoLexedIndex;
    // 조건 지시문: 같은 깊이의 다음 갈래(#elif·#else·#endif) 줄 색인이다. #define: 매크로 정의
    // (LexedSource::defines) 색인이다.
    uint32 link = NoLexedIndex;
    // SourceLines 꼴로 통째로 쓸 때 text 앞에서부터 쓰는 byte 수다. 0이면 통째로 쓸 수 없다.
    uint32 sourceBytes = 0;
    DirectiveKind directive = DirectiveKind::None;
    // 매크로가 없어도 전개를 거쳐야 하는 줄이다(결정성을 깨는 내장 이름 — 오류로 알린다).
    bool expand = false;
};

// #define 줄 하나의 정의다. error가 있으면 정의가 잘못되었다.
struct LexedDefine {
    MacroDefinition definition;
    uint32 error = NoLexedIndex;
};

struct LexedSource {
    explicit LexedSource(Allocator& allocator) noexcept
        : arena(allocator), lines(allocator), tokens(allocator), names(allocator),
          defines(allocator), errors(allocator) {
    }

    TextArena arena;
    // 가상 경로다(오류 위치, arena).
    StringView path;
    Array<LexedLine> lines;
    Array<LexedToken> tokens;
    Array<uint32> names;
    Array<LexedDefine> defines;
    Array<ShaderSourceStatus> errors;
    // 줄 읽기의 오류(닫히지 않은 주석, trigraph)다. 앞 줄을 모두 처리한 뒤에 알린다.
    ShaderSourceStatus end;
    // 비활성 구역을 link로 건너뛰어도 되는가(조건의 짝이 모두 맞는다).
    bool balanced = false;

    // 이 객체가 쥔 메모리의 어림(byte)이다. 캐시의 상한에 쓴다.
    usize MemoryBytes() const noexcept;

    Token MakeToken(const LexedLine& line, const LexedToken& token, uint32 serial) const noexcept;

    // line의 토큰을 out 뒤에 더한다. 할당이 실패하면 false다.
    bool AppendTokens(const LexedLine& line, uint32 serial, Array<Token>& out) const noexcept;
};

// 정규화한 text를 나눈다. out은 빈 상태로 받고 path·text를 out.arena에 필요한 만큼 복사한다. 원문의
// 오류는 out에 적어 두고 성공으로 돌아온다. 할당이 실패하면 false다.
bool LexSource(Allocator& allocator, SymbolTable& symbols, StringView path, StringView text,
               LexedSource& out) noexcept;

// 캐시 항목 하나의 저장소다. 넣은 뒤에는 바뀌지 않는다.
struct CachedSource {
    explicit CachedSource(Allocator& allocator) noexcept : lexed(allocator) {
    }

    // 찾는 열쇠다(lexed.arena): 트리 파일은 가상 경로, 메모리 원문은 경로 + NUL + 내용 해시다.
    StringView key;
    StringView path;
    ContentHash hash{};
    ShaderSourceStatus loadStatus;
    ShaderSourceStatus normalizeStatus;
    LexedSource lexed;
};

} // namespace rocks::shader::preprocess_detail
