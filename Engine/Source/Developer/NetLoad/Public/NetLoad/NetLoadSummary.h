#pragma once

#include <NetLoad/NetLoadRun.h>

// 부하 장면의 결과를 줄이고 합격을 가린다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net {

// 여러 tick에서 잰 값의 분포다. 단위는 넣은 값의 것이다.
struct NetLoadSpread {
    double mean = 0.0;
    double median = 0.0;
    double p99 = 0.0;
    double most = 0.0;
};

// values를 정렬한다. 비었으면 모두 0이다. p99는 값의 99%가 그 이하인 가장 작은 값이다.
ROCKS_NETLOAD_API NetLoadSpread SpreadOf(Span<double> values) noexcept;

// 하나라도 있으면 안 되는 것이다. 여러 번 돌리면 가장 나쁜 것을 본다.
struct NetLoadFaults {
    // 재는 동안의 네트워크 할당의 수다.
    double allocations = 0.0;
    // 한 tick의 길이를 넘긴 tick의 수다. 앞은 네트워크만으로, 뒤는 frame 전체로 넘긴 것이다.
    double networkOverruns = 0.0;
    double frameOverruns = 0.0;
    double starved = 0.0;
};

// 장면 하나를 한 번 돌린 결과다. 시간은 ms다.
struct NetLoadSummary {
    NetLoadSpread network;
    NetLoadSpread stages[NetStageCount];
    // 패킷을 쓰는 데 가장 오래 걸린 연결 하나다.
    NetLoadSpread longest;
    NetLoadSpread frame;
    double totalMiB = 0.0;
    double storeMiB = 0.0;
    double objectMiB = 0.0;
    double connectionMiB = 0.0;
    // 연결 하나가 1초에 받는 byte다.
    double bytesPerSecond = 0.0;
    double meanScope = 0.0;
    double pending = 0.0;
    NetLoadFaults faults;
    // 진단 단계가 낮아 할당과 가장 긴 연결을 세지 못했으면 거짓이다.
    bool isDetailed = false;
};

// 오류: OutOfMemory.
ROCKS_NETLOAD_API Result<NetLoadSummary> TrySummarize(const NetLoadDesc& desc,
                                                      const NetLoadReport& report) noexcept;

// 여러 번을 하나로 줄인다. 값마다 가운데 것(짝수면 큰 쪽)이고, faults는 가장 나쁜 것이다. 비면 안
// 된다. NetLoadMaxRuns까지다.
inline constexpr usize NetLoadMaxRuns = 32;
ROCKS_NETLOAD_API NetLoadSummary CombineRuns(Span<const NetLoadSummary> runs) noexcept;

enum class NetLoadGoal : uint8 {
    Met,
    NotMet,
    // 할당을 세지 않아 가릴 수 없다.
    NotMeasured,
};

// Steady의 합격선이다. 네트워크의 p99, 네트워크 메모리(캡처 ring 제외).
inline constexpr double NetLoadGoalMs = 4.0;
inline constexpr double NetLoadGoalMiB = 150.0;

// 합격선 둘을 지키고 faults가 모두 0이면 Met이다.
ROCKS_NETLOAD_API NetLoadGoal JudgeSteady(const NetLoadSummary& summary) noexcept;

} // namespace rocks::net
