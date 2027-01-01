#include "../Posix/PosixPlatform.h"

#include <Platform/Fatal.h>

#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <sched.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

// Android(Linux 커널, bionic) POSIX hook이다.
namespace rocks::platform::detail {

int64 PosixModifiedTicks(const struct stat& state) noexcept {
    // 0001-01-01부터 1970-01-01까지는 719162일이다. 0001-01-01 이전·9999-12-31 이후(UE FDateTime
    // 범위 밖)는 알 수 없음(0)으로 둔다.
    constexpr int64 Offset = 719162ll * 864000000000ll;
    constexpr int64 MaxTicks = 3155378975999999999ll;
    const int64 seconds = static_cast<int64>(state.st_mtim.tv_sec);
    if (seconds < -Offset / 10000000ll || seconds > (MaxTicks - Offset) / 10000000ll) {
        return 0;
    }
    return seconds * 10000000ll + state.st_mtim.tv_nsec / 100 + Offset;
}

// renameat2(RENAME_NOREPLACE)는 대상이 있으면 원자적으로 실패한다. bionic의 renameat2 wrapper는 API
// 30부터라 system call을 직접 부른다. 커널이나 파일 시스템이 지원하지 않으면(ENOSYS·EINVAL) 검사 후
// rename으로 대신하며, 이 경우 검사와 rename 사이에 생긴 대상은 덮어쓸 수 있다.
int PosixRenameNoReplace(const char* from, const char* to) noexcept {
    const long result = syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE);
    if (result == 0) {
        return 0;
    }
    if (errno != ENOSYS && errno != EINVAL) {
        return -1;
    }
    struct stat existing{};
    if (lstat(to, &existing) == 0) {
        errno = EEXIST;
        return -1;
    }
    if (errno != ENOENT) {
        return -1;
    }
    return rename(from, to);
}

int PosixFullSync(int descriptor) noexcept {
    return fsync(descriptor);
}

// "전체 resident 공유 …"를 쪽 수로 적은 한 줄이다.
bool PosixTryProcessResidentMemory(uint64& bytes) noexcept {
    int descriptor = -1;
    do {
        descriptor = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) {
        return false;
    }

    char text[128];
    ssize_t count = 0;
    do {
        count = read(descriptor, text, sizeof(text));
    } while (count < 0 && errno == EINTR);
    (void)close(descriptor);

    ssize_t at = 0;
    while (at < count && text[at] != ' ') {
        ++at;
    }

    ++at;
    const ssize_t begin = at;
    uint64 pages = 0;
    for (; at < count && text[at] >= '0' && text[at] <= '9'; ++at) {
        pages = pages * 10 + static_cast<uint64>(text[at] - '0');
    }

    const long pageBytes = sysconf(_SC_PAGESIZE);
    if (at <= begin || pageBytes <= 0) {
        return false;
    }

    bytes = pages * static_cast<uint64>(pageBytes);
    return true;
}

uint64 PosixThreadId() noexcept {
    return static_cast<uint64>(gettid());
}

// bionic은 main thread도 pthread_getattr_np로 스택 범위를 준다(/proc/self/maps와 rlimit에서
// 구한다).
void PosixCurrentThreadStack(uptr& low, uptr& high) noexcept {
    pthread_attr_t attributes;
    if (pthread_getattr_np(pthread_self(), &attributes) != 0) {
        Fatal("pthread_getattr_np failed");
    }

    void* address = nullptr;
    size_t size = 0;
    const int queried = pthread_attr_getstack(&attributes, &address, &size);
    pthread_attr_destroy(&attributes);
    if (queried != 0) {
        Fatal("pthread_attr_getstack failed");
    }

    low = reinterpret_cast<uptr>(address);
    high = low + static_cast<uptr>(size);
}

// CLOCK_MONOTONIC의 ns를 그대로 tick으로 쓴다(주파수 10^9). 초를 ns로 바꾸기 전에 상한을 검사해
// wrap된 값을 반환하지 않는다.
uint64 PosixMonotonicTicks() noexcept {
    timespec time{};
    if (clock_gettime(CLOCK_MONOTONIC, &time) != 0 || time.tv_sec < 0) {
        Fatal("clock_gettime failed");
    }

    constexpr uint64 NanosecondsPerSecond = 1000000000;
    const uint64 seconds = static_cast<uint64>(time.tv_sec);
    if (seconds >
        (NumericLimits<uint64>::Max() - (NanosecondsPerSecond - 1)) / NanosecondsPerSecond) {
        Fatal("Monotonic clock overflow");
    }

    return seconds * NanosecondsPerSecond + static_cast<uint64>(time.tv_nsec);
}

uint64 PosixMonotonicTickFrequency() noexcept {
    return 1000000000;
}

// CLOCK_MONOTONIC 기준 조건 변수다. 시스템 시각 변경이 시한 대기에 영향을 주지 않는다.
void PosixInitializeCondition(pthread_cond_t* condition) noexcept {
    pthread_condattr_t attributes;
    if (pthread_condattr_init(&attributes) != 0) {
        Fatal("pthread_condattr_init failed");
    }
    if (pthread_condattr_setclock(&attributes, CLOCK_MONOTONIC) != 0) {
        Fatal("pthread_condattr_setclock failed");
    }
    const int result = pthread_cond_init(condition, &attributes);
    if (pthread_condattr_destroy(&attributes) != 0 || result != 0) {
        Fatal("pthread_cond_init failed");
    }
}

int PosixTimedWait(pthread_cond_t* condition, pthread_mutex_t* mutex, uint32 timeoutMs) noexcept {
    timespec deadline{};
    if (clock_gettime(CLOCK_MONOTONIC, &deadline) != 0) {
        Fatal("clock_gettime failed");
    }
    deadline.tv_sec += static_cast<time_t>(timeoutMs / 1000);
    deadline.tv_nsec += static_cast<long>(timeoutMs % 1000) * 1000000;
    if (deadline.tv_nsec >= 1000000000) {
        deadline.tv_nsec -= 1000000000;
        ++deadline.tv_sec;
    }
    return pthread_cond_timedwait(condition, mutex, &deadline);
}

// Linux의 MADV_FREE는 4.5 이상 커널에서만 지원되므로 모든 Android 커널에서 동작하는 MADV_DONTNEED를
// 쓴다. PROT_NONE으로 막은 뒤이므로 즉시 회수되어도 의미가 같다.
int PosixDecommitAdvice() noexcept {
    return MADV_DONTNEED;
}

// UE 5.8 AndroidPlatformMemory.cpp 646–650·656과 같다: commit은 아무 일도 하지 않고 decommit은
// MADV_DONTNEED다(다음 접근은 0으로 채운 새 페이지를 받는다).
void PosixOpenCommit(void*, usize) noexcept {
}

int PosixOpenDecommit(void* address, usize bytes) noexcept {
    return madvise(address, bytes, MADV_DONTNEED);
}

// Linux는 이름을 15 byte(NUL 제외)까지 받고 길면 ERANGE로 거부하므로 UTF-8 문자 경계에서 자른다.
void PosixSetCurrentThreadName(const char* name) noexcept {
    constexpr usize LinuxNameBytes = 15;
    char truncated[LinuxNameBytes + 1]{};
    usize length = 0;
    while (length < LinuxNameBytes && name[length] != '\0') {
        truncated[length] = name[length];
        ++length;
    }

    if (name[length] != '\0') {
        // 잘린 자리가 문자 중간이면 그 문자의 시작(연속 byte가 아닌 곳)까지 물린다.
        while (length > 0 && (static_cast<uint8>(name[length]) & 0xC0u) == 0x80u) {
            --length;
        }

        truncated[length] = '\0';
    }

    static_cast<void>(pthread_setname_np(pthread_self(), truncated));
}

// Android 스레드 우선순위는 nice 값이다(android.os.Process THREAD_PRIORITY_* 값, UE Android도 같은
// 방식). 앱 권한으로 낮출 수 없는 값(음수 nice)은 커널이 거부할 수 있고 그때는 그대로 둔다.
bool PosixSetThreadPriority(pthread_t, uint64 threadId, ThreadPriority priority) noexcept {
    // 번호 0은 부르는 스레드를 뜻하므로, 아직 번호를 적지 않은 스레드는 거절한다.
    if (threadId == 0) {
        return false;
    }

    int nice = 0;
    switch (priority) {
    case ThreadPriority::Lowest:
        nice = 19;
        break;
    case ThreadPriority::BelowNormal:
        nice = 10;
        break;
    case ThreadPriority::Normal:
        break;
    case ThreadPriority::AboveNormal:
        nice = -4;
        break;
    case ThreadPriority::Highest:
        nice = -8;
        break;
    }

    return setpriority(PRIO_PROCESS, static_cast<id_t>(threadId), nice) == 0;
}

// nice 값을 PosixSetThreadPriority의 다섯 눈금(19·10·0·-4·-8) 중 가장 가까운 단계로 바꾼다.
// getpriority는 -1도 정상 값이라 errno로 실패를 가린다.
bool PosixGetCurrentThreadPriority(ThreadPriority& priority) noexcept {
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, static_cast<id_t>(gettid()));
    if (nice == -1 && errno != 0) {
        return false;
    }

    const int steps[] = {19, 10, 0, -4, -8};
    const ThreadPriority levels[] = {ThreadPriority::Lowest, ThreadPriority::BelowNormal,
                                     ThreadPriority::Normal, ThreadPriority::AboveNormal,
                                     ThreadPriority::Highest};
    int best = 0;
    for (int index = 1; index < 5; ++index) {
        const int distance = nice - steps[index];
        const int bestDistance = nice - steps[best];
        if ((distance < 0 ? -distance : distance) <
            (bestDistance < 0 ? -bestDistance : bestDistance)) {
            best = index;
        }
    }

    priority = levels[best];
    return true;
}

// Android 공개 NDK 라이브러리(libvulkan.so 등)는 링커 namespace가 이름으로 찾아야 한다. 앱
// namespace는 /system 절대 경로 열기를 막을 수 있으므로(Android 7 이후) 이름 그대로 넘긴다.
const char* PosixSystemLibraryDirectory() noexcept {
    return "";
}

// affinity(taskset·cgroup cpuset)로 제한된 프로세스가 쓸 수 있는 수다(UE UnixPlatformMisc와 같은
// 방식). 조회에 실패하면 online 수로 대신한다.
uint32 PosixLogicalProcessorCount() noexcept {
    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0) {
        const int count = CPU_COUNT(&allowed);
        if (count > 0) {
            return static_cast<uint32>(count);
        }
    }

    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    return online <= 0 ? 1u : static_cast<uint32>(online);
}

} // namespace rocks::platform::detail
