#pragma once

#include "NetMetricsBatch.h"

#include <Core/Text/StringBuilder.h>

namespace rocks::net {

// 로그의 큰 값이 들어가는 크기다. 파일의 줄도 같다. 끝의 줄바꿈까지다.
inline constexpr usize NetMetricsMaxLineBytes = 4'000;
// 서버와 월드의 이름이 줄에서 차지하는 상한이다.
inline constexpr usize NetMetricsNameBytes = 128;
// 흔한 회선에서 조각나지 않는 크기다.
inline constexpr usize NetMetricsMaxStatsdBytes = 1'400;

// JSON 한 줄을 쓴다. line은 비어 있고 자리가 NetMetricsMaxLineBytes 이상이다. 넘치면 faults를
// 뒤에서부터 빼고 cut에 수를 적는다. batch의 배열은 정렬된다. 오류: 이름이 UTF-8이 아니면
// InvalidArgument, 이름이 NetMetricsNameBytes보다 길어 다 들어가지 않으면 CapacityExceeded.
ROCKS_NETDIAGNOSTICS_API Result<void> WriteNetMetricsLine(const NetMetricsIdentity& identity,
                                                          NetMetricsBatch& batch,
                                                          StringBuilderBase& line) noexcept;

// 값 하나가 samples에서 차지하는 가장 흔한 길이다. 이만큼 자리를 잡아 둔다.
inline constexpr usize NetMetricsSampleBytes = 10;

// WriteNetMetricsLine의 줄 끝("}"와 줄바꿈)을 대신하는 글이다: ,"samples":{"tick_ms":[…],
// "network_ms":[…]}}와 줄바꿈. 값은 tick의 차례대로이고 ms로 소수 넷째 자리까지다. 줄을 쓰면 배열이
// 정렬되므로 먼저 부른다. 오류: text의 것.
ROCKS_NETDIAGNOSTICS_API Result<void> WriteNetMetricsSamples(const NetMetricsBatch& batch,
                                                             StringBuilderBase& text) noexcept;
// 위의 글이 대신하는, 줄 끝의 byte 수다.
inline constexpr usize NetMetricsLineEndBytes = 2;

// statsd의 글을 datagram 크기로 나눠 받는다.
class NetMetricsStatsdSink {
public:
    virtual void OnDatagram(StringView text) noexcept = 0;

protected:
    ~NetMetricsStatsdSink() = default;
};

// 이름은 "prefix.tick.network_ms.p99"의 꼴이다. 구간의 수는 c, 나머지는 g다. 글인 칸은 빠진다.
ROCKS_NETDIAGNOSTICS_API void WriteNetMetricsStatsd(const NetMetricsIdentity& identity,
                                                    NetMetricsBatch& batch, StringView prefix,
                                                    NetMetricsStatsdSink& sink) noexcept;

// JSON으로 적었을 때 NetMetricsNameBytes를 넘지 않는 앞부분이다. 글자 사이에서 자른다.
ROCKS_NETDIAGNOSTICS_API StringView CutMetricsName(StringView name) noexcept;

// statsd 이름에 쓸 수 없는 글자를 _로 바꿔 붙인다. isPart면 점도 바꾼다(이름의 한 마디).
ROCKS_NETDIAGNOSTICS_API Result<void> AppendStatsdName(StringBuilderBase& out, StringView text,
                                                       bool isPart) noexcept;

// 여러 묶음을 모아 사람이 읽는 한 줄을 만든다.
class NetMetricsSummary {
public:
    // 그만큼은 할당하지 않고 모은다. 쓰는 스레드의 할당이 tick의 할당을 재는 데 섞이지 않는다.
    Result<void> TryReserve(usize ticks, usize faults) noexcept;

    // 자리를 더 얻지 못하면 그 묶음의 tick이 분위 값에서 빠진다.
    void Add(const NetMetricsBatch& batch) noexcept;

    double Seconds() const noexcept {
        return seconds_;
    }

    bool IsEmpty() const noexcept {
        return tickCount_ == 0;
    }

    // 한 줄을 쓰고 비운다. 끝에 줄바꿈이 없다.
    void Take(const NetMetricsIdentity& identity, StringBuilderBase& line) noexcept;

private:
    Array<float> tickMs_{NetAllocator()};
    Array<float> networkMs_{NetAllocator()};
    Array<uint64> faults_{NetAllocator()};
    double seconds_ = 0.0;
    uint64 tickCount_ = 0;
    uint64 overrunTicks_ = 0;
    uint64 droppedTicks_ = 0;
    uint64 sentWireBytes_ = 0;
    uint64 recvWireBytes_ = 0;
    uint64 netBytes_ = 0;
    uint32 players_ = 0;
};

} // namespace rocks::net
