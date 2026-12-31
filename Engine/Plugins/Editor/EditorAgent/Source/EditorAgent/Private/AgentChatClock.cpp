#include "AgentChatClock.h"

#include <Platform/Clock.h>

namespace rocks::editor {

namespace {

constexpr uint64 NanosecondsPerMillisecond = 1000000;

uint64 SystemMilliseconds() noexcept {
    // 0은 "모름"이므로 쓰지 않는다.
    return platform::MonotonicNanoseconds() / NanosecondsPerMillisecond + 1;
}

} // namespace

AgentChatClock AgentChatClock::System() noexcept {
    return {.milliseconds = &SystemMilliseconds, .now = &DateTime::UtcNow};
}

} // namespace rocks::editor
