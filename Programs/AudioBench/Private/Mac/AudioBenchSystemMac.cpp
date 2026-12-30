#include "../AudioBenchSystem.h"

#include <sys/sysctl.h>
#include <sys/types.h>

// macOS 기기 설명이다: CPU 이름(machdep.cpu.brand_string), OS 판(kern.osproductversion), 최대
// 주파수(hw.cpufrequency_max — Apple silicon에는 없어 모름). 전원 상태는 IOKit이 필요해 모름이다.
namespace audio_bench {

namespace {

constexpr rocks::uint64 HertzPerMegahertz = 1000000;

void ReadText(const char* name, char* out, rocks::usize capacity) noexcept {
    size_t size = capacity;
    if (sysctlbyname(name, out, &size, nullptr, 0) != 0) {
        out[0] = '\0';
        return;
    }

    out[capacity - 1] = '\0';
}

} // namespace

void QueryBenchSystemInfo(BenchSystemInfo& out) noexcept {
    out = BenchSystemInfo{};
    ReadText("machdep.cpu.brand_string", out.cpuName, BenchTextBytes);
    char version[BenchTextBytes] = {};
    ReadText("kern.osproductversion", version, BenchTextBytes);
    constexpr char Prefix[] = "macOS ";
    rocks::usize length = 0;
    for (; Prefix[length] != '\0'; ++length) {
        out.osName[length] = Prefix[length];
    }

    for (rocks::usize index = 0; version[index] != '\0' && length + 1 < BenchTextBytes; ++index) {
        out.osName[length++] = version[index];
    }

    out.osName[length] = '\0';
    rocks::uint64 hertz = 0;
    size_t size = sizeof(hertz);
    if (sysctlbyname("hw.cpufrequency_max", &hertz, &size, nullptr, 0) == 0) {
        out.cpuMaxMhz = static_cast<rocks::uint32>(hertz / HertzPerMegahertz);
    }
}

// macOS는 지금 주파수를 보고하지 않는다(모름).
rocks::uint32 QueryCurrentCpuMhz() noexcept {
    return 0;
}

} // namespace audio_bench
