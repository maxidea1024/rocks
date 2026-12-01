#include "../AudioBenchSystem.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <powerbase.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 기기 설명이다: CPU 이름(레지스트리 ProcessorNameString), OS(DisplayVersion·
// CurrentBuildNumber), CPU 최대·현재 MHz(CallNtPowerInformation ProcessorInformation — 첫 논리
// 프로세서), 전원(GetSystemPowerStatus).
namespace audio_bench {

namespace {

// CallNtPowerInformation(ProcessorInformation)이 논리 프로세서마다 채우는 구조다(SDK 헤더에 없어
// 문서 정의를 둔다).
struct ProcessorPowerInformation {
    ULONG number;
    ULONG maxMhz;
    ULONG currentMhz;
    ULONG mhzLimit;
    ULONG maxIdleState;
    ULONG currentIdleState;
};

constexpr BYTE AcLineOnline = 1;
constexpr BYTE AcLineOffline = 0;

bool ReadRegistryText(const char* key, const char* value, char* out, DWORD capacity) noexcept {
    DWORD size = capacity;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, out, &size) !=
        ERROR_SUCCESS) {
        out[0] = '\0';
        return false;
    }

    return true;
}

void Append(char* out, rocks::usize& length, const char* text) noexcept {
    for (rocks::usize index = 0; text[index] != '\0' && length + 1 < BenchTextBytes; ++index) {
        out[length++] = text[index];
    }

    out[length] = '\0';
}

// 첫 논리 프로세서의 전원 정보다(CallNtPowerInformation은 모든 논리 프로세서 배열을 요구한다).
bool QueryFirstProcessor(ProcessorPowerInformation& out) noexcept {
    const rocks::uint32 processors = rocks::platform::LogicalProcessorCount();
    rocks::SystemAllocator allocator;
    rocks::Array<ProcessorPowerInformation> power(allocator);
    if (processors == 0 || !power.TryResize(processors) ||
        CallNtPowerInformation(
            ProcessorInformation, nullptr, 0, power.Data(),
            static_cast<ULONG>(sizeof(ProcessorPowerInformation) * processors)) != 0) {
        return false;
    }

    out = power[0];
    return true;
}

} // namespace

rocks::uint32 QueryCurrentCpuMhz() noexcept {
    ProcessorPowerInformation first = {};
    return QueryFirstProcessor(first) ? first.currentMhz : 0;
}

void QueryBenchSystemInfo(BenchSystemInfo& out) noexcept {
    out = BenchSystemInfo{};
    (void)ReadRegistryText("HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                           "ProcessorNameString", out.cpuName, BenchTextBytes);
    constexpr const char* VersionKey = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    char display[BenchTextBytes] = {};
    char build[BenchTextBytes] = {};
    (void)ReadRegistryText(VersionKey, "DisplayVersion", display, BenchTextBytes);
    (void)ReadRegistryText(VersionKey, "CurrentBuildNumber", build, BenchTextBytes);
    rocks::usize length = 0;
    // ProductName은 Windows 11에서도 "Windows 10"이라 쓰지 않는다(빌드 번호가 판을 가른다).
    Append(out.osName, length, "Windows ");
    Append(out.osName, length, display);
    Append(out.osName, length, " build ");
    Append(out.osName, length, build);

    ProcessorPowerInformation first = {};
    if (QueryFirstProcessor(first)) {
        out.cpuMaxMhz = first.maxMhz;
        out.cpuCurrentMhz = first.currentMhz;
    }

    SYSTEM_POWER_STATUS status = {};
    if (GetSystemPowerStatus(&status)) {
        out.power = status.ACLineStatus == AcLineOnline    ? BenchPower::AcLine
                    : status.ACLineStatus == AcLineOffline ? BenchPower::Battery
                                                           : BenchPower::Unknown;
    }
}

} // namespace audio_bench
