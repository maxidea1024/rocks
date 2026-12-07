#include <Platform/Memory.h>
#include <Platform/Process.h>

#include <errno.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/event.h>
#include <unistd.h>

// macOS·iOS 공용 프로세스 조회다(자기 ID·다른 프로세스 생존과 종료 대기·실행 파일 경로). 자식
// 프로세스 생성은 macOS(Mac/Process.cpp)만 하고 iOS는 Unsupported다(Docs/Design/IosPlatform.ko.md
// 4절 ND4).
namespace rocks::platform {

uint32 CurrentProcessId() noexcept {
    return static_cast<uint32>(getpid());
}

bool IsProcessRunning(uint32 processId) noexcept {
    if (processId == 0 || processId > static_cast<uint32>(NumericLimits<pid_t>::Max())) {
        return false;
    }

    // 신호 0은 존재와 권한만 확인한다. 권한이 없으면(EPERM) 있는 프로세스다.
    return kill(static_cast<pid_t>(processId), 0) == 0 || errno == EPERM;
}

WaitResult WaitForProcessExit(uint32 processId, uint32 timeoutMilliseconds) noexcept {
    if (processId == 0 || processId > static_cast<uint32>(NumericLimits<pid_t>::Max())) {
        return WaitResult::Failed;
    }

    const int queue = kqueue();
    if (queue < 0) {
        return WaitResult::Failed;
    }

    // NOTE_EXIT는 끝난(회수 전 zombie 포함) 프로세스에도 온다. 등록이 ESRCH면 이미 없다.
    struct kevent change;
    EV_SET(&change, static_cast<uintptr_t>(processId), EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT,
           0, nullptr);
    if (kevent(queue, &change, 1, nullptr, 0, nullptr) != 0) {
        const int error = errno;
        close(queue);
        return error == ESRCH ? WaitResult::Signaled : WaitResult::Failed;
    }

    struct timespec timeout{};
    timeout.tv_sec = static_cast<time_t>(timeoutMilliseconds / 1000u);
    timeout.tv_nsec = static_cast<long>((timeoutMilliseconds % 1000u) * 1'000'000u);
    struct kevent event;
    int received = 0;
    do {
        received = kevent(queue, nullptr, 0, &event, 1,
                          timeoutMilliseconds == InfiniteTimeout ? nullptr : &timeout);
    } while (received < 0 && errno == EINTR);

    close(queue);
    if (received > 0) {
        return WaitResult::Signaled;
    }

    return received == 0 ? WaitResult::TimedOut : WaitResult::Failed;
}

FileStatus GetExecutablePath(char* buffer, usize capacity, usize& bytes) noexcept {
    if (buffer == nullptr && capacity != 0) {
        return {FileCode::InvalidArgument, 0};
    }

    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    auto* raw = static_cast<char*>(AlignedAllocate(size + 1u, 1));
    if (raw == nullptr) {
        return {FileCode::OutOfMemory, 0};
    }

    if (_NSGetExecutablePath(raw, &size) != 0) {
        AlignedFree(raw);
        return {FileCode::SystemError, 0};
    }

    char resolved[PATH_MAX];
    const char* path = realpath(raw, resolved) != nullptr ? resolved : raw;
    usize length = 0;
    while (path[length] != '\0') {
        ++length;
    }

    FileStatus status;
    if (length + 1u > capacity) {
        bytes = length;
        status = {FileCode::Overflow, 0};
    } else {
        MemoryCopy(buffer, path, length);
        buffer[length] = '\0';
        bytes = length;
    }

    AlignedFree(raw);
    return status;
}

} // namespace rocks::platform
