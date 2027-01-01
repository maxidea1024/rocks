#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStageClock.h>
#include <NetBase/NetStat.h>

namespace rocks::net {

inline constexpr double NetMetricsSecondsPerNs = 1e-9;
inline constexpr double NetMetricsBitsPerByte = 8.0;

// 히스토그램에서 얻은 것이라 25%까지 어림이다.
struct NetMetricsSpread {
    uint64 count = 0;
    double p50 = 0.0;
    double p95 = 0.0;
    double maximum = 0.0;
};

// 접속한 것이 있을 때만 싣는 분포들이다.
enum class NetMetricsJoinValue : uint8 {
    HandshakeMs,
    SyncMs,
    LevelsMs,
    SyncBytes,
    SyncObjects,
    Count
};

inline constexpr usize NetMetricsJoinValueCount = static_cast<usize>(NetMetricsJoinValue::Count);

// 연결마다의 값들이다. 연결의 차례는 뜻이 없다. 쓰는 쪽이 정렬한다.
struct NetMetricsValues {
    Array<float> values{NetAllocator()};
    // 구간에 본 가장 큰 값이다. 끝난 때에는 없는 연결의 것일 수 있다.
    float maximum = 0.0F;
};

// 구간 하나의 값이다(Docs/Design/GameNetworking 7.56절). 게임 스레드가 채우고 NetMetricsWriter의
// 스레드가 쓴다. 자리는 돌려쓴다.
struct NetMetricsBatch {
    // 배열의 자리는 그대로 두고 값을 비운다.
    void Clear() noexcept;

    DateTime time;
    uint64 sequence = 0;
    double seconds = 0.0;
    bool isFinal = false;

    // 월드의 이름이다. 길면 잘려 있다.
    char world[128] = {};
    usize worldBytes = 0;
    uint32 workers = 0;
    uint32 bots = 0;
    uint32 players = 0;
    uint32 connections = 0;
    uint64 objects = 0;

    // tick마다의 원래 값이다. 자리가 모자라 넣지 못한 것도 최댓값에는 든다.
    Array<float> tickMs{NetAllocator()};
    Array<float> networkMs{NetAllocator()};
    double maxTickMs = 0.0;
    double maxNetworkMs = 0.0;
    uint64 tickCount = 0;
    uint64 unsampledTicks = 0;
    uint64 overrunTicks = 0;
    uint64 droppedTicks = 0;

    uint64 stageNs[NetStageCount] = {};
    uint64 laneNs = 0;
    uint64 processCpuNs = 0;
    uint64 processBytes = 0;
    uint64 netBytes = 0;
    bool hasProcessCpu = false;
    bool hasProcessBytes = false;

    uint64 sentDatagrams = 0;
    uint64 recvDatagrams = 0;
    uint64 sentBytes = 0;
    uint64 recvBytes = 0;
    uint64 sentWireBytes = 0;
    uint64 recvWireBytes = 0;
    uint64 rpcsReceived = 0;

    // 초당 bit와 패킷이다. IP와 UDP의 머리가 들어 있다.
    NetMetricsValues sentBps;
    NetMetricsValues recvBps;
    NetMetricsValues sentPps;
    NetMetricsValues recvPps;
    NetMetricsValues rttMs;
    NetMetricsValues lossPct;
    NetMetricsValues rateBps;
    NetMetricsValues starved;

    uint64 joins = 0;
    NetMetricsSpread joined[NetMetricsJoinValueCount];

    // NetMetricsIdentity::faults와 같은 차례다.
    Array<uint64> faults{NetAllocator()};
};

// 서버가 도는 동안 바뀌지 않는 값이다.
struct NetMetricsIdentity {
    String serverName{NetAllocator()};
    String build{NetAllocator()};
    String configuration{NetAllocator()};
    uint64 run = 0;
    uint32 maxPlayers = 0;
    uint32 tickRate = 0;
    uint16 port = 0;
    // 0이 아닐 때만 싣는 통계다. 앞의 것이 더 중요하다.
    Array<const NetStat*> faults{NetAllocator()};
};

} // namespace rocks::net
