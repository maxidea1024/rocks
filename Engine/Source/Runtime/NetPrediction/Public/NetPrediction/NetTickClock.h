#pragma once

#include <Base/Types.h>
#include <NetPrediction/NetRecentMinimum.h>

namespace rocks::net {

struct NetTickClockSettings {
    // tick 하나의 실제 길이다.
    uint64 tickNs = 16'666'667;
    // 입력이 서버에서 이만큼(tick) 기다리게 맞춘다(net.clock.margin).
    double margin = 1.0;
    // 늦을 때 더하고 이를 때 빼는 빠르기의 상한이다(net.clock.max_speedup·max_slowdown).
    double maxSpeedup = 0.05;
    double maxSlowdown = 0.01;
    // 이보다 많이 모자란 것이 이어지면 건너뛴다(net.clock.jump_ticks).
    uint32 jumpTicks = 4;
    // 서버가 여유를 모으는 창이다(net.clock.window_ms).
    uint32 windowMs = 250;
};

// 시뮬레이션의 자리다: 마지막으로 돈 tick과, 다음 tick까지 쌓인 비율이다.
struct NetTickPosition {
    NetTick tick;
    double fraction = 0.0;
};

// 처음 tick을 정할 때 아는 것이다. 모두 이쪽의 시계다.
struct NetTickStart {
    NetTick serverTick;     // 가장 새로 받은 서버 tick
    uint64 arrivalNs = 0;   // 그것을 받은 시각
    uint64 roundTripNs = 0; // 왕복 시간의 평활값
    uint64 variationNs = 0; // 그 흔들림
    uint64 nowNs = 0;
};

struct NetTickAdjustment {
    // GameClock::SetFixedAccumulationScale에 준다.
    double scale = 1.0;
    // 참이면 스텝을 쌓지 않는다(SetFixedAccumulationHeld).
    bool held = false;
    // 0이 아니면 이만큼 앞으로 간다. 부르는 쪽은 그 tick들을 반복 입력으로 돌리고 보낸다.
    uint32 jump = 0;
    // 참이면 건너뛰기로 메울 수 없다. NetTickClock::FirstTick으로 tick을 다시 놓고 Clear를 부른다.
    bool restart = false;
};

// 클라이언트의 tick이 서버보다 알맞게 앞서도록 빠르기를 정하는 것이다(Docs/Design/GameNetworking
// 9.18절). 입력은 서버가 그 tick을 돌리기 조금 전에 도착해야 한다.
//
// 서버가 알린 여유에서 그 입력을 보낸 때의 앞섬을 빼면 회선과 서버의 몫만 남는다. 거기에 지금의
// 앞섬을 더한 것이 지금 보내는 입력의 여유다. 그래서 왕복하는 동안 이미 고친 것을 두 번 고치지
// 않고, 두 기기의 시계가 다른 것도 저절로 들어간다. 늦은 것은 빨리, 이른 것은 천천히 고친다. tick은
// 늘기만 한다.
//
// 사용 예(frame마다, 이번 frame의 입력을 보낸 뒤):
//   clock.OnSent(firstNewTick, position, nowNs);
//   const NetTickAdjustment next = clock.Update(position, nowNs);
//   (void)world.Clock().SetFixedAccumulationScale(next.scale);
//   world.Clock().SetFixedAccumulationHeld(next.held);
class ROCKS_NETPREDICTION_API NetTickClock {
public:
    // 한 번에 건너뛰는 상한이다.
    static constexpr uint32 MaxJumpTicks = 8;
    // 모자란 것이 이보다 크면 다시 놓는다. 서버가 그동안 입력을 하나도 쓰지 못했다.
    static constexpr double RestartTicks = 16.0;
    // 여유가 목표보다 이만큼 더 크면 스텝을 멈춘다. 서버의 queue가 차기 전이다.
    static constexpr double HoldTicks = 8.0;

    explicit NetTickClock(const NetTickClockSettings& settings) noexcept;

    // 처음 돌릴 tick이다. 그 입력이 서버에 제때 닿는다.
    static NetTick FirstTick(const NetTickClockSettings& settings,
                             const NetTickStart& start) noexcept;

    // 창의 길이는 처음 것을 쓴다. tick의 길이가 바뀌면 잰 것을 버린다.
    void SetSettings(const NetTickClockSettings& settings) noexcept;
    // 잰 것을 모두 버린다. 시간이 멈췄다 이어진 때에 쓴다.
    void Clear() noexcept;

    // first부터 position.tick까지의 입력을 지금 처음 보냈다. 보낸 것이 없으면 부르지 않는다.
    void OnSent(NetTick first, const NetTickPosition& position, uint64 nowNs) noexcept;
    // 서버가 입력 tick의 여유를 알렸다. 보낸 때를 잊은 tick이면 아무 일도 하지 않는다.
    void OnReport(double margin, NetTick tick, uint64 nowNs) noexcept;
    NetTickAdjustment Update(const NetTickPosition& position, uint64 nowNs) noexcept;

    bool HasReport() const noexcept {
        return hasReport_;
    }

    // 마지막 Update에서 구한, 지금 보내는 입력의 여유다(tick 단위). 진단에 쓴다.
    double ExpectedMargin() const noexcept {
        return expected_;
    }

private:
    static constexpr uint32 SentCapacity = 256;

    struct Sent {
        NetTick tick;
        uint64 ns = 0;
    };

    double InTicks(uint64 ns) const noexcept;

    NetTickClockSettings settings_;
    Sent sent_[SentCapacity];
    NetRecentMinimum leadLoss_;  // 보낼 때 시뮬레이션의 자리보다 뒤처졌던 만큼(음수)
    NetRecentMinimum slowBases_; // 늦출지는 오래 본 것으로 정한다
    double newestLeadLoss_ = 0.0;
    double base_ = 0.0; // 가장 새 보고에서 앞섬을 뺀 것
    double expected_ = 0.0;
    uint64 reportNs_ = 0;
    uint64 firstReportNs_ = 0;
    uint64 shortSinceNs_ = 0;
    bool hasReport_ = false;
    bool hasNewReport_ = false;
    bool isShort_ = false;
    bool held_ = false;
};

} // namespace rocks::net
