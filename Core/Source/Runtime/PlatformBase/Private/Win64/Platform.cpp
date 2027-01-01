#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/ProcessMemory.h>
#include <Platform/Sync.h>
#include <Base/Checked.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <Psapi.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

#include <malloc.h>
#include <stdlib.h>

namespace rocks::platform {

void* AlignedAllocate(usize bytes, usize alignment) noexcept {
    if (bytes == 0 || !IsPowerOfTwo(alignment) || bytes > MaxSize - (alignment - 1)) {
        return nullptr;
    }

    // 1/2/4-byte 요청도 지원하되 CRT가 요구하는 최소 정렬 이상으로 올린다.
    if (alignment < sizeof(void*)) {
        alignment = sizeof(void*);
    }

    return _aligned_malloc(bytes, alignment);
}

void AlignedFree(void* address) noexcept {
    _aligned_free(address);
}

// ns 변환(MonotonicNanoseconds)은 플랫폼 공통 Private/Common/Clock.cpp가 이 두 값으로 한다.
uint64 MonotonicTicks() noexcept {
    LARGE_INTEGER counter{};
    if (!QueryPerformanceCounter(&counter) || counter.QuadPart < 0) {
        Fatal("QueryPerformanceCounter failed");
    }

    return static_cast<uint64>(counter.QuadPart);
}

// 주파수는 부팅 때 정해져 바뀌지 않는다. 호출마다 읽어도 비용이 작아 따로 캐시하지 않는다.
uint64 MonotonicTickFrequency() noexcept {
    LARGE_INTEGER frequency{};
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) {
        Fatal("QueryPerformanceFrequency failed");
    }

    return static_cast<uint64>(frequency.QuadPart);
}

CpuTimesQuery QueryCpuTimes(CpuTimes& times) noexcept {
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    FILETIME created{};
    FILETIME exited{};
    FILETIME processKernel{};
    FILETIME processUser{};
    // 프로세서 그룹이 여럿(논리 코어 64개 초과)이면 기계 전체 값이 모든 그룹을 합하는지 확인하지
    // 못했다 — 이 프로세스 값(모든 그룹 스레드의 합)과 기준이 다를 수 있어 읽지 않는다.
    if (GetActiveProcessorGroupCount() > 1) {
        return CpuTimesQuery::Unsupported;
    }

    if (!GetSystemTimes(&idle, &kernel, &user) ||
        !GetProcessTimes(GetCurrentProcess(), &created, &exited, &processKernel, &processUser)) {
        return CpuTimesQuery::Failed;
    }

    const auto value = [](const FILETIME& time) noexcept {
        return (static_cast<uint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    const uint64 kernelTime = value(kernel);
    const uint64 idleTime = value(idle);
    if (kernelTime < idleTime) {
        return CpuTimesQuery::Failed;
    }

    // GetSystemTimes의 커널 시간은 idle을 포함한다.
    times.systemBusy = kernelTime - idleTime + value(user);
    times.systemTotal = kernelTime + value(user);
    times.process = value(processKernel) + value(processUser);
    return CpuTimesQuery::Ok;
}

bool TryProcessCpuTime(uint64& nanoseconds) noexcept {
    FILETIME created{};
    FILETIME exited{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        return false;
    }

    const auto value = [](const FILETIME& time) noexcept {
        return (static_cast<uint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    };
    constexpr uint64 NanosecondsPerTick = 100;
    nanoseconds = (value(kernel) + value(user)) * NanosecondsPerTick;
    return true;
}

bool TryProcessResidentMemory(uint64& bytes) noexcept {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    // psapi.lib 없이 kernel32에서 부른다.
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) {
        return false;
    }

    bytes = counters.WorkingSetSize;
    return true;
}

bool TryUtcTicks(int64& ticks) noexcept {
    FILETIME time{};
    GetSystemTimePreciseAsFileTime(&time);
    // FILETIME은 1601-01-01부터의 100ns다. 0001-01-01부터 1601-01-01까지는 584388일이다.
    constexpr int64 Offset = 584388ll * 864000000000ll;
    constexpr uint64 MaxTicks = 3155378975999999999ull;
    const uint64 value = (static_cast<uint64>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    if (value > MaxTicks - static_cast<uint64>(Offset)) {
        return false;
    }

    ticks = static_cast<int64>(value) + Offset;
    return true;
}

int64 UtcTicks() noexcept {
    int64 ticks = 0;
    if (!TryUtcTicks(ticks)) {
        Fatal("UTC clock is outside the DateTime range");
    }

    return ticks;
}

bool TryLocalOffsetTicks(int64 utcTicks, int64& offset) noexcept {
    // FILETIME은 1601-01-01부터의 100ns다(TryUtcTicks와 같은 기준 차).
    constexpr int64 FileTimeOffset = 584388ll * 864000000000ll;
    if (utcTicks < FileTimeOffset) {
        return false;
    }

    const uint64 utcValue = static_cast<uint64>(utcTicks - FileTimeOffset);
    FILETIME utcFile{};
    utcFile.dwLowDateTime = static_cast<DWORD>(utcValue & 0xFFFFFFFFull);
    utcFile.dwHighDateTime = static_cast<DWORD>(utcValue >> 32);
    SYSTEMTIME utcSystem{};
    SYSTEMTIME localSystem{};
    FILETIME localFile{};
    if (!FileTimeToSystemTime(&utcFile, &utcSystem) ||
        !SystemTimeToTzSpecificLocalTime(nullptr, &utcSystem, &localSystem) ||
        !SystemTimeToFileTime(&localSystem, &localFile)) {
        return false;
    }

    // SYSTEMTIME은 ms 단위라 지역 값에 ms 아래가 빠진다 — 오프셋은 분 단위라 원래 값의 나머지를
    // 다시 맞춘다.
    const uint64 localValue =
        (static_cast<uint64>(localFile.dwHighDateTime) << 32) | localFile.dwLowDateTime;
    constexpr int64 TicksPerMillisecond = 10000;
    const int64 truncated = static_cast<int64>(utcValue) -
                            static_cast<int64>(utcValue % static_cast<uint64>(TicksPerMillisecond));
    offset = static_cast<int64>(localValue) - truncated;
    return true;
}

uint64 CurrentThreadId() noexcept {
    return static_cast<uint64>(GetCurrentThreadId());
}

void WriteDiagnostic(const char* bytes, usize count) noexcept {
    const HANDLE errorStream = GetStdHandle(STD_ERROR_HANDLE);
    if (bytes == nullptr || errorStream == nullptr || errorStream == INVALID_HANDLE_VALUE) {
        return;
    }

    // WriteFile은 DWORD 길이를 받으므로 나눠 쓴다. 진행이 없으면(실패·0 byte) 멈춘다.
    constexpr usize MaxChunk = 1u << 30;
    while (count != 0) {
        const DWORD chunk = static_cast<DWORD>(count < MaxChunk ? count : MaxChunk);
        DWORD written = 0;
        if (!WriteFile(errorStream, bytes, chunk, &written, nullptr) || written == 0) {
            return;
        }

        bytes += written;
        count -= written;
    }
}

} // namespace rocks::platform
