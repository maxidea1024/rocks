#include <Platform/SystemLog.h>

#include <os/log.h>

namespace rocks::platform {

// iOS 앱은 stderr를 보는 사람이 없으므로 unified logging(os_log)에
// 쓴다(Docs/Design/IosPlatform.ko.md 4절 ND5). subsystem "com.rocks", category "Rocks"로 남겨
// Console·`log stream --predicate 'subsystem == "com.rocks"'`로 본다. os_log는 할당 없이 어느
// 스레드에서나 부를 수 있다.

namespace {

os_log_t RocksLog() noexcept {
    // os_log_create는 같은 subsystem·category에 같은 객체를 돌려준다. 정적 초기화 한 번이다.
    static os_log_t log = os_log_create("com.rocks", "Rocks");
    return log;
}

os_log_type_t TypeOf(SystemLogLevel level) noexcept {
    switch (level) {
    case SystemLogLevel::Verbose:
    case SystemLogLevel::Debug:
        return OS_LOG_TYPE_DEBUG;
    case SystemLogLevel::Info:
        return OS_LOG_TYPE_INFO;
    case SystemLogLevel::Warning:
        return OS_LOG_TYPE_DEFAULT;
    case SystemLogLevel::Error:
        return OS_LOG_TYPE_ERROR;
    case SystemLogLevel::Fatal:
        return OS_LOG_TYPE_FAULT;
    }

    return OS_LOG_TYPE_DEFAULT;
}

} // namespace

bool HasSystemLog() noexcept {
    return true;
}

void WriteSystemLogLine(SystemLogLevel level, const char* text) noexcept {
    // 줄 내용은 개발 로그라 공개(%{public}s)로 남긴다. 그러지 않으면 기기 로그에서 <private>로
    // 가려진다.
    os_log_with_type(RocksLog(), TypeOf(level), "%{public}s", text);
}

} // namespace rocks::platform
