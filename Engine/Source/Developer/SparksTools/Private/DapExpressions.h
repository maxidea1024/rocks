#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <SparksCompiler/Compilation.h>

#include "DapSources.h"

// 디버거의 식을 게임에 보낼 코드로 바꾼다(Docs/Design/SparksDebugger.ko.md 6.3절). 게임이 모듈을
// 읽은 때의 원문(DapSources)으로 컴파일하므로, 멈춘 동안 고친 파일은 식에 들지 않는다.
namespace rocks::sparks::tools::detail {

class DapExpressions final {
public:
    // sources는 이 객체보다 오래 산다.
    DapExpressions(Allocator& allocator, DapSources& sources) noexcept
        : allocator_(allocator), sources_(sources), known_(allocator) {
    }

    // file의 place에 멈췄을 때의 식 expression을 컴파일해 Base64 글자를 code에 둔다. 같은 식은 다시
    // 컴파일하지 않는다. 식이 틀렸으면 false이고 problem에 한 문장을 붙인다. 실패: 할당 실패.
    Result<bool> Compile(const DapSourceFile& file, SourceLocation place, StringView expression,
                         ProbeKind kind, String& code, StringBuilderBase& problem) noexcept;

    // 원문을 다시 읽었다.
    void Clear() noexcept {
        known_.Clear();
    }

private:
    struct Known {
        explicit Known(Allocator& allocator) noexcept
            : key(allocator), expression(allocator), text(allocator) {
        }

        String key; // 파일(DapSourceFile::key)
        String expression;
        String text; // 코드(compiled)나 까닭
        SourceLocation place;
        ProbeKind kind = ProbeKind::Value;
        bool compiled = false;
    };

    Result<bool> CompileNew(const DapSourceFile& file, SourceLocation place, StringView expression,
                            ProbeKind kind, String& code, StringBuilderBase& problem) noexcept;

    Allocator& allocator_;
    DapSources& sources_;
    Array<Known> known_;
};

// breakpoint의 횟수 조건이다. test는 `==`·`>`·`>=`·`<`·`<=`·`%` 가운데 하나다(비면 조건이 없다).
struct DapHitCondition {
    StringView test;
    uint64 count = 0;
};

// 사람이 적은 횟수 조건(`5`, `>= 3`, `%10`)을 읽는다. 읽을 수 없으면 false다.
bool DapReadHitCondition(StringView text, DapHitCondition& out) noexcept;

// 로그 메시지(`Health is {Health}`)를 Sparks 문자열 식(`"Health is ${Health}"`)으로 바꿔 out에
// 붙인다. `\{`는 중괄호 글자다. 짝이 맞지 않거나 빈 식이면 false이고 problem에 한 문장을 붙인다.
bool DapReadLogMessage(StringView text, StringBuilderBase& out,
                       StringBuilderBase& problem) noexcept;

} // namespace rocks::sparks::tools::detail
