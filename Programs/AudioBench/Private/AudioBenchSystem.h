#pragma once

#include <Base/Types.h>

// 측정 기록 머리의 기기 설명이다(Docs/Design/AudioSystem 3.18·3.50.10절). 플랫폼마다
// Private/Win64·Mac·Generic이 채운다. 모르는 값은 빈 문자열·0·Unknown이다.
namespace audio_bench {

inline constexpr rocks::usize BenchTextBytes = 160;

enum class BenchPower : rocks::uint8 {
    Unknown,
    Battery,
    AcLine
};

struct BenchSystemInfo {
    char cpuName[BenchTextBytes] = {};
    char osName[BenchTextBytes] = {};
    // CPU 주파수(MHz — 첫 논리 프로세서)다. 0은 모름이다.
    rocks::uint32 cpuMaxMhz = 0;
    rocks::uint32 cpuCurrentMhz = 0;
    BenchPower power = BenchPower::Unknown;
};

// 지금 기기를 조사한다(실패한 항목은 모름으로 둔다).
void QueryBenchSystemInfo(BenchSystemInfo& out) noexcept;

// OS가 보고하는 지금 CPU MHz(첫 논리 프로세서 — 많은 CPU에서 기준 클럭으로 고정 보고된다)다. 0은
// 모름이다. 칸 앞뒤에 읽어 열 제한을 본다.
rocks::uint32 QueryCurrentCpuMhz() noexcept;

} // namespace audio_bench
