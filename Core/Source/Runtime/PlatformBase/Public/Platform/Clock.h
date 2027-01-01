#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 경과 시간·deadline 비교용 단조 시계다. UTC나 영속 timestamp로 사용하지 않는다.
// 반환 단위는 ns지만 실제 해상도·변환 정밀도까지 1ns임을 보장하지 않는다.
// MonotonicTicks와 같은 원천을 읽어 ns로 바꾼 값이다(MonotonicTicks 설명 참조).
// OS 조회 실패나 표현 범위 초과는 잘못된 시간 대신 Fatal로 종료한다.
ROCKS_PLATFORMBASE_API uint64 MonotonicNanoseconds() noexcept;

// ns를 ms로 바꾸는 배수다(경과 시간·시간 제한의 단위 변환 — 1 ms = 10^6 ns).
inline constexpr uint64 NanosecondsPerMillisecond = 1'000'000;

// MonotonicNanoseconds를 ms로 버림한 값이다. ms 단위 시간 제한·캐시 시각 비교에 쓴다(같은 원천이라
// MonotonicNanoseconds와 섞어 비교할 때는 단위만 맞추면 된다).
//
// 사용 예:
//   const uint64 deadlineMs = MonotonicMilliseconds() + timeoutMs;
//   if (MonotonicMilliseconds() >= deadlineMs) { Cancel(); }
inline uint64 MonotonicMilliseconds() noexcept {
    return MonotonicNanoseconds() / NanosecondsPerMillisecond;
}

// 단조 시계의 원시 tick이다(UE FPlatformTime::Cycles64 대응). 계측(trace)처럼 호출 비용이 중요하고
// 단위 변환을 나중에 몰아서 하는 곳에 쓴다. 경과 시간·deadline 계산은 MonotonicNanoseconds를 쓴다.
// - 원천: Windows QueryPerformanceCounter, macOS·iOS mach_absolute_time, Linux·Android
//   clock_gettime(CLOCK_MONOTONIC)의 ns 값.
// - MonotonicNanoseconds와 같은 원천이다. 같은 시점에 읽은 두 값은
//   MonotonicNanoseconds() == ticks / 주파수 × 10^9(소수 버림)의 관계를 지킨다.
// - 0의 기준 시점은 정하지 않는다(부팅 시각 등 플랫폼마다 다르다). 값끼리 빼서만 쓴다.
// - 절전 중 시간이 tick에 들어가는지는 원천을 따른다(Windows는 들어가고, Apple·Linux 계열은
//   빠진다). 프로세스 사이에서는 같은 기기 안에서만 비교한다.
// 같은 스레드의 연속 호출은 감소하지 않는다. OS 조회 실패는 Fatal이다.
//
// 사용 예:
//   const uint64 start = MonotonicTicks();
//   DoWork();
//   const uint64 elapsed = MonotonicTicks() - start;
//   const double seconds = double(elapsed) / double(MonotonicTickFrequency());
ROCKS_PLATFORMBASE_API uint64 MonotonicTicks() noexcept;

// MonotonicTicks의 초당 tick 수다. 0이 아니고 프로세스 수명 동안 바뀌지 않는다.
// Windows는 QueryPerformanceFrequency, Apple은 mach_timebase_info에서 구한 10^9 × denom / numer
// (정수로 나누어떨어지지 않는 timebase는 반올림한다), Linux·Android는 10^9다.
// OS 조회 실패나 표현할 수 없는 주파수는 Fatal이다.
ROCKS_PLATFORMBASE_API uint64 MonotonicTickFrequency() noexcept;

// 현재 UTC 시각을 0001-01-01 00:00:00 UTC부터의 100ns tick으로 반환한다(rocks::DateTime 표현).
// 벽시계이므로 사용자·NTP 조정으로 뒤로 갈 수 있다. 경과 시간·deadline에는 MonotonicNanoseconds를
// 쓴다. 윤초는 반영하지 않는다(OS가 돌려주는 POSIX/Windows 시각 그대로). OS 조회 실패나 표현
// 범위(0001-01-01–9999-12-31) 밖이면 Fatal이다.
ROCKS_PLATFORMBASE_API int64 UtcTicks() noexcept;

// UtcTicks와 같은 값을 ticks에 쓰고 true를 돌려준다. OS 조회 실패나 표현 범위 밖이면 Fatal 대신
// false이고 ticks는 바꾸지 않는다. 실패해도 멈추면 안 되는 곳(로그 출력 스레드의 UTC 환산)이 쓴다.
ROCKS_PLATFORMBASE_API bool TryUtcTicks(int64& ticks) noexcept;

// utcTicks(UtcTicks와 같은 표현) 순간의 OS 지역 시간대 오프셋(지역 − UTC, 100ns tick)을 offset에
// 쓰고 true를 돌려준다. 그 순간에 맞는 일광 절약 시간을 포함한다(지금이 아니라 그 날짜의 규칙).
// Windows는 SystemTimeToTzSpecificLocalTime(현재 시간대 설정), POSIX는 localtime_r의 tm_gmtoff다.
// OS 변환 실패·표현할 수 없는 시각(Windows FILETIME 1601년 전 등)은 false이고 offset은 바꾸지
// 않는다. 화면 표시용이다(저장·비교는 UTC로 한다).
//
// 사용 예:
//   int64 offset = 0;
//   if (TryLocalOffsetTicks(utc, offset)) { /* 지역 벽시계 = utc + offset */ }
ROCKS_PLATFORMBASE_API bool TryLocalOffsetTicks(int64 utcTicks, int64& offset) noexcept;
// CPU 사용 시간 누적값이다(100 ns 단위 — 기준 시점은 정하지 않으므로 같은 프로세스에서 읽은 값끼리
// 빼서만 쓴다). 기계 전체 값은 모든 논리 코어의 합이다.
struct CpuTimes {
    // 기계 전체가 바빴던 시간이다(커널 + 사용자, idle 제외).
    uint64 systemBusy = 0;
    // 기계 전체 시간이다(커널 + 사용자 — idle 포함).
    uint64 systemTotal = 0;
    // 이 프로세스의 모든 스레드가 쓴 시간이다(커널 + 사용자).
    uint64 process = 0;
};

// QueryCpuTimes 결과다.
enum class CpuTimesQuery : uint8 {
    Ok,
    // 이 플랫폼이나 기계(Windows 프로세서 그룹 여럿)에서는 읽지 않는다(times는 그대로다).
    Unsupported,
    // OS 조회가 실패했다(times는 그대로다).
    Failed,
};

// 기계 전체와 이 프로세스의 CPU 사용 시간 누적값을 읽는다(UE FPlatformTime::GetCPUTime 대응 —
// 시간을 재는 실행이 측정 중 다른 프로세스 부하를 확인한다, Docs/Design/UiToolkit 50.6절 UB3c). 두
// 번 읽어 (Δ systemBusy − Δ process) ÷ Δ systemTotal이 다른 프로세스 부하다. Windows는
// GetSystemTimes(커널 값에 idle이 들어 있어 바쁜 시간 = 커널 − idle + 사용자)와
// GetProcessTimes이고, OS 갱신 단위(보통 15.6 ms 타이머 틱)로 바뀐다. 프로세서 그룹이 여럿인
// Windows 기계(논리 코어 64개 초과)와 다른 플랫폼은 Unsupported다.
// 어느 스레드에서나 부를 수 있다.
//
// 사용 예:
//   CpuTimes before;
//   if (QueryCpuTimes(before) == CpuTimesQuery::Ok) { /* ... 일 ... 다시 읽어 뺀다 */ }
ROCKS_PLATFORMBASE_API CpuTimesQuery QueryCpuTimes(CpuTimes& times) noexcept;

// 이 프로세스의 모든 스레드가 쓴 CPU 시간의 누적값(ns, 커널 + 사용자)을 쓰고 true를 돌려준다. 두 번
// 읽은 차를 쓴다. QueryCpuTimes와 달리 기계 전체의 값을 읽지 않으므로 프로세서 그룹이 여럿인
// Windows와 POSIX에서도 된다. Windows는 15.6 ms 타이머 틱의 단위로 바뀐다. OS 조회가 실패하면
// false이고 nanoseconds는 그대로다. 어느 스레드에서나 부를 수 있다.
//
// 사용 예:
//   uint64 before = 0;
//   if (TryProcessCpuTime(before)) { /* ... 일 ... 다시 읽어 뺀다 */ }
ROCKS_PLATFORMBASE_API bool TryProcessCpuTime(uint64& nanoseconds) noexcept;

// 현재 native thread의 식별 값이다. 종료된 thread의 ID는 OS가 재사용할 수 있으므로
// 장기 보존하는 작업·객체의 generation이나 프로세스 간 식별자를 대체하지 않는다.
ROCKS_PLATFORMBASE_API uint64 CurrentThreadId() noexcept;

} // namespace rocks::platform
