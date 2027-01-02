#pragma once

#include <Base/Types.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetTick.h>
#include <NetPrediction/NetControlLayout.h>
#include <NetPrediction/NetInputRing.h>
#include <NetPrediction/NetTickClock.h>
#include <NetTransport/NetConnection.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetSendLedger.h>

namespace rocks::net {

struct NetClientTicksDesc {
    // tickNs는 서버의 시간 배율이 1일 때의 길이다.
    NetTickClockSettings clock;
    uint8 worldEpoch = 0;
    // 이 월드에서 처음 보낼 패킷의 번호다. 앞 패킷의 결말은 무시한다.
    uint64 firstPacket = 0;
};

struct NetClientTickCounts {
    uint64 jumps = 0;
    uint64 jumpedTicks = 0;
    uint64 restarts = 0; // 너무 뒤처져 tick을 다시 놓은 횟수
    uint64 holds = 0;    // 멈춰 기다리기 시작한 횟수
};

// World의 시계가 이 frame에 따라야 하는 것이다.
struct NetClientTickState {
    // GameClock::SetFixedAccumulationScale.
    double scale = 1.0;
    // GameClock::SetFixedAccumulationHeld.
    bool held = true;
    // GameClock::SetNetPaused.
    bool paused = false;
    // GameClock::SetTimeScale.
    float timeScale = 1.0F;
};

// 클라이언트 쪽 tick이다(Docs/Design/GameNetworking 9.16–9.18절). World의 고정 스텝 수를 서버의
// tick 번호로 옮기고, 입력이 서버에 제때 닿도록 World의 시계를 조절하며, Input frame을 쓰고 Clock
// frame을 읽는다. 서버의 짝은 NetServerTicks다.
//
// 사용 예:
//   ticks.OnServerTick(tick, arrivalNs);                 // State를 읽을 때마다
//   ticks.ReadClock(reader, arrivalNs, nowNs);           // Clock frame마다
//   if (canPlay && ticks.CanStart()) { ticks.Start(rttNs, variationNs, clock.FixedStepCount(),
//                                                  nowNs); }
//   ticks.Advance(clock.FixedStepCount(), alpha);        // 송신 단계마다
//   if (ticks.WriteInput(packet, nowNs, redundancy)) { /* 다음 패킷에 다시 */ }
//   const NetClientTickState next = ticks.Update(rttNs, variationNs, nowNs); // 송신 뒤
class ROCKS_NETPREDICTION_API NetClientTicks {
public:
    explicit NetClientTicks(const NetClientTicksDesc& desc) noexcept;

    // 설정이 바뀌었다. tickNs와 창의 길이는 처음 것을 쓴다.
    void SetSettings(const NetTickClockSettings& settings) noexcept;

    // 서버가 그 tick까지 돌렸다는 것을 arrivalNs에 들었다. 앞서 들은 것보다 낡았으면 무시한다.
    void OnServerTick(NetTick tick, uint64 arrivalNs) noexcept;
    // 다른 월드의 것과 이미 읽은 것보다 낡은 것은 받고 버린다.
    NetFrameOutcome ReadClock(NetBitReader& reader, uint64 arrivalNs, uint64 nowNs) noexcept;

    // 서버가 정한, 이쪽이 조종하는 묶음이다. 비었으면 없다. 대상이 아직 이쪽에 없을 수 있다.
    const NetControlLayout& Layout() const noexcept {
        return layout_;
    }

    // 구성을 새로 받을 때마다 오른다. 0이면 받은 적이 없다.
    uint32 LayoutRevision() const noexcept {
        return layoutRevision_;
    }

    // Clock을 읽을 때마다 바뀐다. 차례가 뒤바뀐 낡은 Clock은 무시한다.
    const NetControlReport& Control() const noexcept {
        return control_;
    }

    // 서버의 tick을 알아 시작할 수 있는지다.
    bool CanStart() const noexcept {
        return newestServerTick_.IsValid();
    }

    bool HasStarted() const noexcept {
        return started_;
    }

    // 다음에 도는 스텝의 tick을 정한다. 그 앞의 입력은 없다. CanStart가 참일 때 한 번 부른다.
    void Start(uint64 roundTripNs, uint64 variationNs, uint64 stepCount, uint64 nowNs) noexcept;

    // World가 고정 스텝을 stepCount번 돌렸을 때의 tick이다. 시작하지 않았으면 0이다.
    NetTick TickAt(uint64 stepCount) const noexcept {
        return started_ ? NetTick(base_ + stepCount) : NetTick{};
    }

    // 이 frame의 스텝이 모두 돌았다. alpha는 StepPlan::interpolationAlpha다.
    void Advance(uint64 stepCount, double alpha) noexcept;

    // 아직 보내지 않은 tick이 있으면 Input frame을 쓴다. 도착을 모르는 앞의 것을 redundancy개까지
    // 겹쳐 싣고, 자리가 모자라면 겹친 것부터 뺀다. history는 그 tick들의 입력이고 조종하는 것이
    // 없으면 null이다. 보낼 것이 남았으면 참이고 다음 패킷에 다시 부른다.
    bool WriteInput(NetPacketWriter& packet, uint64 nowNs, uint32 redundancy,
                    const NetInputHistory* history = nullptr) noexcept;
    void OnPacketFate(const NetPacketFate& fate) noexcept;

    // 이 frame에 들은 것으로 시계를 정한다. 건너뛰거나 다시 놓으면 tick이 바로 앞으로
    // 간다.
    NetClientTickState Update(uint64 roundTripNs, uint64 variationNs, uint64 nowNs) noexcept;

    const NetClientTickCounts& Counts() const noexcept {
        return counts_;
    }

    NetTick NewestServerTick() const noexcept {
        return newestServerTick_;
    }

    // 지금 보내는 입력이 서버에서 기다릴 tick 수다. 아직 모르면 0이다.
    double ExpectedMargin() const noexcept {
        return clock_.HasReport() ? clock_.ExpectedMargin() : 0.0;
    }

private:
    void ApplyTimeScale() noexcept;
    NetTick FirstTick(uint64 roundTripNs, uint64 variationNs, uint64 nowNs) const noexcept;
    // stepCount번 뒤의 다음 스텝을 first로 한다.
    void Place(NetTick first, uint64 stepCount) noexcept;

    NetTickClockSettings settings_; // tickNs는 배율이 1일 때의 것이다
    NetTickClock clock_;
    NetTickPosition position_;
    NetClientTickCounts counts_;
    NetControlLayout layout_;
    uint32 layoutRevision_ = 0;
    NetControlReport control_{};
    NetTick layoutTick_{}; // layout_을 실은 Clock의 것이다
    uint64 firstPacket_;
    uint64 base_ = 0; // 스텝 수에 더하면 tick이다. 한 바퀴 돌 수 있다
    NetTick firstTick_;
    NetTick newestSent_;
    // newestSent_에서 i만큼 앞의 입력이 도착했으면 bit i다.
    uint64 arrived_ = 0;
    NetTick newestServerTick_;
    uint64 serverTickNs_ = 0;
    NetTick newestClock_;
    float timeScale_ = 1.0F;
    uint8 worldEpoch_;
    bool started_ = false;
    bool paused_ = false;
    bool held_ = false;
};

} // namespace rocks::net
