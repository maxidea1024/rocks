#include "PlumeCodeLexer.h"
#include "PlumeCodeParser.h"

#include <PlumeCompiler/PlumeCodeParse.h>

// Plume 코드 구문 분석 입구다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3).
namespace rocks {

Result<PlumeCodeTree> ParsePlumeCode(StringView code, PlumeCodeForm form,
                                     Allocator& allocator) noexcept {
    using Out = Result<PlumeCodeTree>;
    Array<plume_compiler_detail::PlumeCodeToken> tokens(allocator);
    if (auto lexed = plume_compiler_detail::LexPlumeCode(code, tokens); !lexed) {
        return Out::Failure(lexed.Error());
    }

    PlumeCodeTree tree(allocator);
    plume_compiler_detail::PlumeCodeParser parser(tokens.View(), tree, allocator);
    if (!parser.Run(form)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(Move(tree));
}

} // namespace rocks
