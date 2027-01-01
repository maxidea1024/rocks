#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetStatRegistry.h>
#include <NetBase/NetTime.h>

namespace rocks::net {

inline constexpr uint32 NetStatDefaultIntervalMs = 1'000;
// 이력이 갖는 발행 횟수다. 기본 간격에서 120초다.
inline constexpr uint32 NetStatHistoryCount = 120;

struct NetStatPublisherDesc {
    NetStatRole role = NetStatRole::Client;
    // 0이면 기본 간격이다(net.stats.interval).
    uint32 intervalMs = NetStatDefaultIntervalMs;
    uint8 detail = NetStatDetailed;
    // 이력이 갖는 발행 횟수다. 0이면 이력이 없다. 통계마다 이만큼 자리를 잡으므로, 한 프로세스에서
    // 수백 개를 돌리는 봇은 0으로 둔다.
    uint32 historyCount = NetStatHistoryCount;
    // Trace 카운터에 더한다. 카운터는 역할마다 하나라, 한 프로세스의 봇들이 켜면 서로 덮는다.
    bool usesTrace = true;
};

// 이력의 한 칸이다.
// - counter와 host gauge: value는 초당 값(counter) 또는 값(gauge)이고 high는 value와 같다.
// - lane·연결·경로 gauge: value는 블록 사이 중앙값, high는 p95다.
// - 히스토그램: 그 간격에 기록한 값의 중앙값과 p95다. 기록이 없었으면 둘 다 0이다.
struct NetStatSample {
    float value = 0.0F;
    float high = 0.0F;
};

// 마지막 발행 때의 값이다.
struct NetStatReading {
    // counter의 누적값, 히스토그램의 기록 수다. Reset 뒤로 센다.
    uint64 total = 0;
    // NetStatSample과 같은 뜻이다.
    double value = 0.0;
    double high = 0.0;
    double maximum = 0.0;
    // gauge에 값을 낸 블록 수다.
    uint32 instances = 0;
};

// host 하나의 통계를 모으고 발행한다(Docs/Design/GameNetworking 10.2절). host 범위 블록을 갖고,
// lane·연결·경로 블록을 붙였다 뗀다. 간격마다 모든 블록을 합쳐 이력에 넣고 Trace 카운터로 낸다.
//
// 타입·RPC·필터 범위의 통계는 이름이 실행 중에 정해지므로 여기서 다루지 않는다(각 표가 갖는다).
//
// 사용 예:
//   NetStatPublisher publisher;
//   if (auto ready = publisher.TryInitialize({.role = NetStatRole::Server}); !ready) { ... }
//   publisher.Host().Add(StatHandshakeHello);
//   publisher.TryAttach(connection.stats);
//   publisher.Update(nowNs);                        // tick마다. 간격이 차면 발행한다
//   const double kbps = publisher.Read(StatSocketSentBytes).value * 8 / 1000;
//   publisher.Detach(connection.stats);             // 연결이 끝나도 합계는 남는다
//
// 스레드: 모든 함수를 한 스레드(게임 스레드)가 부른다. 붙인 블록에는 각자의 소유 스레드가 동시에
// 써도 된다. 떼는 블록에는 그 순간 쓰는 스레드가 없어야 한다.
class ROCKS_NETBASE_API NetStatPublisher {
public:
    NetStatPublisher() noexcept;
    // 붙인 블록이 남아 있으면 떼고, Trace에 더해 둔 host gauge를 되돌린다.
    ~NetStatPublisher() noexcept;

    NetStatPublisher(const NetStatPublisher&) = delete;
    NetStatPublisher& operator=(const NetStatPublisher&) = delete;

    // 지금까지 등록한 통계로 자리를 만든다. 한 번만 부른다(두 번째는 AlreadyExists). 오류:
    // OutOfMemory (다시 부를 수 있다).
    Result<void> TryInitialize(const NetStatPublisherDesc& desc) noexcept;

    // host 범위 블록이다. 이 publisher의 스레드가 쓴다.
    NetStatBlock& Host() noexcept {
        return host_;
    }

    // block은 초기화한 lane·연결·경로·대기열·fleet 범위 블록이어야 한다(그 밖은 InvalidArgument).
    // 어느 publisher에든 붙어 있으면 AlreadyExists, 그리고 OutOfMemory. 이 publisher의 단계를
    // 블록에 넣는다.
    Result<void> TryAttach(NetStatBlock& block) noexcept;

    // 블록의 누적값을 host 합계에 남기고 뗀다. 블록은 0으로 돌아가므로 다시 붙여도 두 번 세지
    // 않는다. 그 연결만의 값이 필요하면 떼기 전에 읽는다. 붙이지 않은 블록이면 아무것도 하지
    // 않는다.
    void Detach(NetStatBlock& block) noexcept;

    // 마지막 발행에서 간격이 지났으면 발행하고 true를 돌려준다. 첫 호출은 기준 시각만 잡는다.
    // nowNs는 단조 시각이다(시험은 가상 시각).
    bool Update(uint64 nowNs) noexcept;

    // 마지막 발행 때의 값이다. 등록하지 않은 통계는 0이다.
    NetStatReading Read(const NetStat& stat) const noexcept;

    // counter의 지금 누적값이다(발행을 기다리지 않는다). Reset 뒤로 센다.
    uint64 Total(const NetStat& stat) const noexcept;

    // 히스토그램의 지금 누적 분포다. Reset 뒤로 센다.
    NetHistogram Distribution(const NetStat& stat) const noexcept;

    // Reset과 무관한 누적값이다. 앞서 읽은 것과의 차로 구간의 값을 구하는 쪽이 쓴다. 뗀 블록의 것도
    // 들어 있다. 등록하지 않았거나 종류가 다른 통계는 0이다.
    uint64 LifetimeTotal(const NetStat& stat) const noexcept;
    NetHistogram LifetimeDistribution(const NetStat& stat) const noexcept;

    // 이력에 든 칸 수다(최대 NetStatPublisherDesc::historyCount).
    uint32 SampleCount() const noexcept {
        return sampleCount_;
    }

    // 이력의 칸이다. age 0이 가장 최근이다. 범위 밖이면 빈 칸이다.
    NetStatSample Sample(const NetStat& stat, uint32 age) const noexcept;

    // 누적값을 지금 0으로 돌린다(net.stats.reset). 이력과 Trace는 그대로다.
    void Reset() noexcept;

    // 세는 단계를 바꾼다. 붙인 블록에도 넣는다.
    void SetDetail(uint8 tier) noexcept;

    // 0이면 기본 간격이다.
    void SetInterval(uint32 intervalMs) noexcept;

private:
    struct CounterState {
        uint64 retired = 0;  // 뗀 블록들의 누적값
        uint64 last = 0;     // 마지막 발행 때의 합
        uint64 baseline = 0; // Reset 때의 합
    };

    struct HistogramState {
        NetHistogram retired;
        NetHistogram last;
        NetHistogram baseline;
    };

    bool Tracks(const NetStat& stat) const noexcept;
    const HistogramState* FindHistogram(const NetStat& stat) const noexcept;
    uint64 SumCounter(const NetStat& stat) const noexcept;
    NetHistogram SumHistogram(const NetStat& stat) const noexcept;

    void Publish(double seconds) noexcept;
    // 발행한 값과 p95를 Trace에 둔다.
    void TraceLevels(const NetStat& stat, const NetStatReading& reading) noexcept;
    NetStatReading PublishCounter(const NetStat& stat, double seconds) noexcept;
    NetStatReading PublishHostGauge(const NetStat& stat) noexcept;
    NetStatReading PublishGauges(const NetStat& stat) noexcept;
    NetStatReading PublishHistogram(const NetStat& stat) noexcept;

    NetStatBlock host_;
    Array<NetStatBlock*> blocks_;
    // 통계 번호로 찾는다.
    Array<CounterState> counters_;
    Array<uint32> histogramSlots_;
    Array<NetStatReading> readings_;
    Array<NetStatSample> history_; // 통계마다 historyCount_칸
    Array<double> tracedGauges_;   // Trace에 더해 둔 host gauge 값
    Array<HistogramState> histograms_;
    Array<double> scratch_; // gauge 분포를 정렬하는 자리. 붙인 블록 수만큼
    uint64 intervalNs_ = NetMsToNs(NetStatDefaultIntervalMs);
    uint64 lastPublishNs_ = 0;
    uint32 statCount_ = 0;
    uint32 historyCount_ = NetStatHistoryCount;
    uint32 sampleCount_ = 0;
    uint32 nextSample_ = 0;
    uint8 detail_ = NetStatDetailed;
    NetStatRole role_ = NetStatRole::Client;
    bool usesTrace_ = true;
    bool started_ = false;
};

} // namespace rocks::net
