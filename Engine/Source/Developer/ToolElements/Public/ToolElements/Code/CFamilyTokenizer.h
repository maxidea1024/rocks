#pragma once

#include <Core/Containers/Span.h>
#include <ToolElements/Code/CodeTokenizer.h>

namespace rocks::ui {

// C 계열 문법의 토큰기다(Docs/Design/UiToolkit 53.13.3절 — UE FHLSLSyntaxTokenizer): 한 줄 주석 //,
// 블록 주석, "문자열"·'문자', 숫자, 줄 처음의 #지시자, 연산자. 키워드와 타입 이름은 언어마다
// 넘긴다. 닫히지 않은 문자열은 줄 끝에서 끝난다.
//
// 사용 예:
//   static constexpr StringView Keywords[] = {"if", "else", "return"};
//   static constexpr StringView Types[] = {"float", "float4"};
//   auto tokenizer = SharedPtr<CFamilyTokenizer>::TryMake(allocator, allocator);
//   (void)tokenizer.Value()->Initialize({.keywords = Keywords, .types = Types});
class ROCKS_TOOLELEMENTS_API CFamilyTokenizer final : public CodeTokenizer {
public:
    struct Args {
        // 배열과 글자는 토큰기보다 오래 살아야 한다(보통 정적 상수). 순서는 상관없다.
        Span<const StringView> keywords{};
        Span<const StringView> types{};
        // #으로 시작하는 지시자가 있는 언어인지다.
        bool preprocessor = true;
    };

    explicit CFamilyTokenizer(Allocator& allocator) noexcept;
    ~CFamilyTokenizer() noexcept override;

    // 실패하면 전과 같다.
    Result<void> Initialize(const Args& args) noexcept;

    Result<uint32> TokenizeLine(StringView line, uint32 state,
                                Array<CodeToken>& out) const noexcept override;
    StringView LineComment() const noexcept override;

private:
    CodeTokenKind WordKind(StringView word) const noexcept;

    // 정렬해 둔 이름이다(이분 탐색).
    Array<StringView> keywords_;
    Array<StringView> types_;
    bool preprocessor_ = true;
};

} // namespace rocks::ui
