#include <TestSupport/Environment.h>

#include <Platform/Environment.h>

namespace rocks::test {

namespace {

// 값의 상한이다(끝 NUL 포함). 시험에 주는 경로에는 넉넉하다.
constexpr usize TestEnvironmentValueBytes = 32 * 1024;

} // namespace

bool ReadEnvironmentVariable(const char* name, StringBuilderBase& out) noexcept {
    char value[TestEnvironmentValueBytes];
    usize bytes = 0;
    return static_cast<bool>(
               platform::ReadEnvironmentVariable(name, value, sizeof(value), bytes)) &&
           static_cast<bool>(out.TryAppend(StringView(value, bytes)));
}

} // namespace rocks::test
