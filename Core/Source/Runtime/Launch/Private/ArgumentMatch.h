#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::launch::detail {

// arguments에 wanted 중 하나가 있는지다. '='로 끝나는 wanted는 값이 붙는 옵션이라 접두로 견준다
// ("--run="은 "--run=text-sync"에 맞는다). 대소문자를 가린다. ApplicationDescription의 인자 목록
// 칸(autoLoadSkipArguments, keepDisabledPluginArguments)이 쓴다.
inline bool HasAnyArgument(Span<const StringView> arguments,
                           Span<const StringView> wanted) noexcept {
    for (const StringView argument : arguments) {
        for (const StringView candidate : wanted) {
            const bool matches =
                candidate.EndsWith("=", StringComparison::CaseSensitive)
                    ? argument.StartsWith(candidate, StringComparison::CaseSensitive)
                    : argument == candidate;
            if (matches) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks::launch::detail
