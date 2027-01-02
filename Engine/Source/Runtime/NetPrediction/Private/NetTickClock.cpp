#include <Core/Math/MathUtility.h>
#include <NetBase/NetTime.h>
#include <NetPrediction/NetTickClock.h>

namespace rocks::net {
namespace {

// 늦출지를 정할 때 이만큼 본다. 드문 지연 하나가 지나갔다고 여유를 바로 줄이지 않는다.
constexpr uint64 SlowWindowNs = 5'000'000'000;
// 모자라거나 남은 것을 이 시간에 걸쳐 없애는 빠르기다.
constexpr double CorrectionSeconds = 0.5;
// 이만큼 남는 것은 그대로 둔다.
constexpr double SlowDeadZone = 0.5;
// 멈췄으면 목표에서 이만큼 위까지 기다린다.
constexpr double HoldRelease = 2.0;
constexpr double MaxStartVariationTicks = 6.0;

} // namespace

NetTickClock::NetTickClock(const NetTickClockSettings& settings) noexcept
    : settings_(settings), leadLoss_(NetMsToNs(settings.windowMs)), slowBases_(SlowWindowNs) {
    settings_.tickNs = settings.tickNs != 0 ? settings.tickNs : 1;
}

NetTick NetTickClock::FirstTick(const NetTickClockSettings& settings,
                                const NetTickStart& start) noexcept {
    const auto tickNs = static_cast<double>(settings.tickNs != 0 ? settings.tickNs : 1);
    const uint64 elapsed = start.nowNs > start.arrivalNs ? start.nowNs - start.arrivalNs : 0;
    const double variation =
        math::Min(static_cast<double>(start.variationNs) * 2.0 / tickNs, MaxStartVariationTicks);
    // 서버의 tick이 여기 오는 데 왕복의 절반, 입력이 가는 데 나머지 절반이 든다.
    const double ahead =
        static_cast<double>(elapsed + start.roundTripNs) / tickNs + settings.margin + variation;
    return start.serverTick + static_cast<uint64>(math::Ceil(ahead));
}

void NetTickClock::SetSettings(const NetTickClockSettings& settings) noexcept {
    const uint64 tickNs = settings.tickNs != 0 ? settings.tickNs : 1;
    if (tickNs != settings_.tickNs) {
        Clear();
    }

    settings_ = settings;
    settings_.tickNs = tickNs;
}

void NetTickClock::Clear() noexcept {
    for (Sent& sent : sent_) {
        sent = Sent{};
    }

    leadLoss_.Clear();
    slowBases_.Clear();
    hasReport_ = false;
    hasNewReport_ = false;
    isShort_ = false;
    held_ = false;
}

double NetTickClock::InTicks(uint64 ns) const noexcept {
    return static_cast<double>(ns) / static_cast<double>(settings_.tickNs);
}

void NetTickClock::OnSent(NetTick first, const NetTickPosition& position, uint64 nowNs) noexcept {
    for (NetTick tick = first; tick <= position.tick; ++tick) {
        sent_[tick.value % SentCapacity] = Sent{.tick = tick, .ns = nowNs};
    }

    // 한 frame에 여럿 돌면 먼저 돈 것이 그만큼 늦게 나간다.
    leadLoss_.Add(-(static_cast<double>(position.tick - first) + position.fraction), first, nowNs);
    newestLeadLoss_ = -position.fraction;
}

void NetTickClock::OnReport(double margin, NetTick tick, uint64 nowNs) noexcept {
    const Sent& sent = sent_[tick.value % SentCapacity];
    if (!tick.IsValid() || sent.tick != tick) {
        return;
    }

    base_ = margin - (static_cast<double>(tick.value) - InTicks(sent.ns));
    slowBases_.Add(base_, tick, nowNs);
    firstReportNs_ = hasReport_ ? firstReportNs_ : nowNs;
    reportNs_ = nowNs;
    hasReport_ = true;
    hasNewReport_ = true;
}

NetTickAdjustment NetTickClock::Update(const NetTickPosition& position, uint64 nowNs) noexcept {
    if (!hasReport_) {
        return {};
    }

    const double lead =
        static_cast<double>(position.tick.value) + position.fraction - InTicks(nowNs);
    const double newest = base_ + lead + newestLeadLoss_;
    const NetRecentMinimum::Entry* loss = leadLoss_.Find(nowNs);
    const double worstLoss = loss != nullptr ? loss->value : newestLeadLoss_;
    expected_ = base_ + lead + worstLoss;
    const bool isNew = hasNewReport_;
    hasNewReport_ = false;

    // 멈춘 동안에는 보낸 것이 없어 보고도 그친다. 마지막 것으로 끝까지 기다린다.
    held_ = newest > settings_.margin + (held_ ? HoldRelease : HoldTicks);
    if (held_) {
        isShort_ = false;
        return {.held = true};
    }

    const uint64 windowNs = NetMsToNs(settings_.windowMs);
    if (nowNs - reportNs_ > windowNs) {
        // 회선이 멈췄다. 낡은 값으로 움직이지 않는다.
        isShort_ = false;
        return {};
    }

    const double tooShort = settings_.margin - newest;
    if (!(tooShort > static_cast<double>(settings_.jumpTicks))) {
        isShort_ = false;
    } else if (!isShort_) {
        isShort_ = true;
        shortSinceNs_ = nowNs;
    } else if (isNew && nowNs - shortSinceNs_ >= windowNs * 2) {
        // 지연 한 번은 서버의 창 하나 동안만 보인다. 그보다 오래 이어진 것이다.
        isShort_ = false;
        if (tooShort > RestartTicks) {
            return {.restart = true};
        }

        return {.jump = math::Min(static_cast<uint32>(math::Ceil(tooShort)), MaxJumpTicks)};
    }

    const double perTick = static_cast<double>(settings_.tickNs) * 1.0e-9 / CorrectionSeconds;
    if (const double lacking = settings_.margin - expected_; lacking > 0.0) {
        return {.scale = 1.0 + math::Min(lacking * perTick, settings_.maxSpeedup)};
    }

    const NetRecentMinimum::Entry* slowBase =
        nowNs - firstReportNs_ >= SlowWindowNs ? slowBases_.Find(nowNs) : nullptr;
    if (slowBase != nullptr) {
        const double left = slowBase->value + lead + worstLoss - settings_.margin - SlowDeadZone;
        if (left > 0.0) {
            return {.scale = 1.0 - math::Min(left * perTick, settings_.maxSlowdown)};
        }
    }

    return {};
}

} // namespace rocks::net
