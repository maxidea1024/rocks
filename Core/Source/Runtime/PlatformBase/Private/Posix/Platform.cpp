#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/ProcessMemory.h>
#include <Platform/Sync.h>
#include <Base/Checked.h>
#include "PosixPlatform.h"
#include <pthread.h>
#include <errno.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

namespace rocks::platform {

void* AlignedAllocate(usize bytes, usize alignment) noexcept {
    if (bytes == 0 || !IsPowerOfTwo(alignment) || bytes > MaxSize - (alignment - 1)) {
        return nullptr;
    }

    // posix_memalign의 포인터 크기 정렬 조건을 충족하면서 더 작은 요청도 수용한다.
    if (alignment < sizeof(void*)) {
        alignment = sizeof(void*);
    }

    void* result = nullptr;
    return posix_memalign(&result, alignment, bytes) == 0 ? result : nullptr;
}

void AlignedFree(void* address) noexcept {
    free(address);
}

// 원천은 OS hook이 고른다(Apple mach_absolute_time, Android CLOCK_MONOTONIC). ns 변환
// (MonotonicNanoseconds)은 플랫폼 공통 Private/Common/Clock.cpp가 이 두 값으로 한다.
uint64 MonotonicTicks() noexcept {
    return detail::PosixMonotonicTicks();
}

uint64 MonotonicTickFrequency() noexcept {
    return detail::PosixMonotonicTickFrequency();
}

// 기계 전체 CPU 시간은 플랫폼마다 원천이 달라(Linux /proc/stat, Apple host_statistics) 아직 읽지
// 않는다 — 시간을 재는 실행은 경고하고 진행한다(UT3 판정은 Win64).
CpuTimesQuery QueryCpuTimes(CpuTimes&) noexcept {
    return CpuTimesQuery::Unsupported;
}

bool TryProcessCpuTime(uint64& nanoseconds) noexcept {
    timespec time{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &time) != 0 || time.tv_sec < 0) {
        return false;
    }

    constexpr uint64 NanosecondsPerSecond = 1'000'000'000;
    nanoseconds =
        static_cast<uint64>(time.tv_sec) * NanosecondsPerSecond + static_cast<uint64>(time.tv_nsec);
    return true;
}

bool TryProcessResidentMemory(uint64& bytes) noexcept {
    return detail::PosixTryProcessResidentMemory(bytes);
}

bool TryUtcTicks(int64& ticks) noexcept {
    timespec time{};
    if (clock_gettime(CLOCK_REALTIME, &time) != 0) {
        return false;
    }

    // 0001-01-01부터 1970-01-01까지는 719162일이다.
    constexpr int64 Offset = 719162ll * 864000000000ll;
    constexpr int64 MaxTicks = 3155378975999999999ll;
    const int64 seconds = static_cast<int64>(time.tv_sec);
    if (seconds < -Offset / 10000000ll || seconds > (MaxTicks - Offset) / 10000000ll) {
        return false;
    }

    ticks = seconds * 10000000ll + static_cast<int64>(time.tv_nsec) / 100 + Offset;
    return true;
}

bool TryLocalOffsetTicks(int64 utcTicks, int64& offset) noexcept {
    // 0001-01-01부터 1970-01-01까지는 719162일이다(TryUtcTicks와 같은 기준 차).
    constexpr int64 UnixOffset = 719162ll * 864000000000ll;
    constexpr int64 TicksPerSecond = 10000000ll;
    const int64 sinceUnix = utcTicks - UnixOffset;
    // 음수 시각은 아래로 내림한 초다(1970년 전).
    const int64 seconds = sinceUnix >= 0 ? sinceUnix / TicksPerSecond
                                         : -((-sinceUnix + TicksPerSecond - 1) / TicksPerSecond);
    const time_t when = static_cast<time_t>(seconds);
    if (static_cast<int64>(when) != seconds) {
        return false;
    }

    tm local{};
    if (localtime_r(&when, &local) == nullptr) {
        return false;
    }

    offset = static_cast<int64>(local.tm_gmtoff) * TicksPerSecond;
    return true;
}

int64 UtcTicks() noexcept {
    int64 ticks = 0;
    if (!TryUtcTicks(ticks)) {
        Fatal("UTC clock query failed or is outside the DateTime range");
    }

    return ticks;
}

uint64 CurrentThreadId() noexcept {
    return detail::PosixThreadId();
}

void WriteDiagnostic(const char* bytes, usize count) noexcept {
    if (bytes == nullptr) {
        return;
    }

    // 부분 쓰기는 이어 쓰고, 오류·진행 없음이면 멈춘다(EINTR만 다시 시도한다).
    while (count != 0) {
        const auto written = write(STDERR_FILENO, bytes, count);
        if (written < 0 && errno == EINTR) {
            continue;
        }

        if (written <= 0) {
            return;
        }

        bytes += written;
        count -= static_cast<usize>(written);
    }
}

} // namespace rocks::platform
