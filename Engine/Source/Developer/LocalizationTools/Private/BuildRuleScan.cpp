#include "BuildRuleScan.h"
#include "CodeTextLexer.h"

// 모듈 규칙의 시험 전용 선언 읽기다(BuildRuleScan.h).
namespace rocks {

namespace {

constexpr StringView RulePropertyName = "TestOnly";

// 이름 바로 앞의 토큰이다(가까운 것이 뒤).
constexpr StringView RuleDeclarationHead[] = {"protected", "override", "bool"};
constexpr usize RuleHeadCount = sizeof(RuleDeclarationHead) / sizeof(RuleDeclarationHead[0]);

BuildRuleTestOnly ReadRuleValue(CodeTextLexer& lexer) noexcept {
    CodeToken token;
    lexer.Next(token);
    if (token.kind != CodeTokenKind::Punct || lexer.TextOf(token) != "=>") {
        return BuildRuleTestOnly::Unreadable;
    }

    lexer.Next(token);
    const StringView value = lexer.TextOf(token);
    const bool isTrue = token.kind == CodeTokenKind::Identifier && value == "true";
    const bool isFalse = token.kind == CodeTokenKind::Identifier && value == "false";
    lexer.Next(token);
    if ((!isTrue && !isFalse) || token.kind != CodeTokenKind::Punct || lexer.TextOf(token) != ";") {
        return BuildRuleTestOnly::Unreadable;
    }

    return isTrue ? BuildRuleTestOnly::True : BuildRuleTestOnly::False;
}

} // namespace

BuildRuleTestOnlyScan ScanBuildRuleTestOnly(StringView rules) noexcept {
    CodeTextLexer lexer(rules);
    // 지난 토큰 셋의 글자다(식별자가 아니면 비었다).
    StringView passed[RuleHeadCount];
    CodeToken token;
    for (lexer.Next(token); token.kind != CodeTokenKind::End; lexer.Next(token)) {
        const StringView text =
            token.kind == CodeTokenKind::Identifier ? lexer.TextOf(token) : StringView();
        if (text == RulePropertyName &&
            passed[RuleHeadCount - 1] == RuleDeclarationHead[RuleHeadCount - 1]) {
            BuildRuleTestOnlyScan found;
            found.line = token.line;
            found.column = token.column;
            found.value = ReadRuleValue(lexer);
            for (usize at = 0; at < RuleHeadCount; ++at) {
                if (passed[at] != RuleDeclarationHead[at]) {
                    found.value = BuildRuleTestOnly::Unreadable;
                }
            }

            return found;
        }

        for (usize at = 1; at < RuleHeadCount; ++at) {
            passed[at - 1] = passed[at];
        }

        passed[RuleHeadCount - 1] = text;
    }

    return {};
}

} // namespace rocks
