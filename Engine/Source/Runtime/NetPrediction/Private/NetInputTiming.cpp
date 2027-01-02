#include <Core/Math/MathUtility.h>
#include <NetPrediction/NetInputTiming.h>

namespace rocks::net {

NetInputTiming::NetInputTiming(uint64 tickNs, uint64 windowNs) noexcept
    : margins_(windowNs), tickNs_(tickNs != 0 ? tickNs : 1) {
}

void NetInputTiming::Start(NetTick lastRun) noexcept {
    for (Entry& entry : entries_) {
        entry = Entry{};
    }

    margins_.Clear();
    lastRun_ = lastRun;
    newest_ = NetTick{};
    gaps_ = 0;
}

void NetInputTiming::ClearMargins() noexcept {
    margins_.Clear();
}

void NetInputTiming::SetTickNs(uint64 tickNs) noexcept {
    tickNs_ = tickNs != 0 ? tickNs : 1;
}

NetInputTiming::Entry& NetInputTiming::EntryOf(NetTick tick) noexcept {
    Entry& entry = entries_[tick.value % EntryCount];
    if (entry.tick != tick) {
        entry = Entry{.tick = tick};
    }

    return entry;
}

void NetInputTiming::AddMargin(double margin, NetTick tick, uint64 nowNs) noexcept {
    constexpr double Limit = RememberedTicks;
    margins_.Add(math::Clamp(margin, -Limit, Limit), tick, nowNs);
}

NetInputArrival NetInputTiming::Arrive(NetTick tick, uint64 arrivalNs) noexcept {
    const int64 ahead = tick - lastRun_;
    if (ahead > int64{QueueTicks}) {
        // 적지 않으면 상대는 낡은 여유만 보고 계속 앞선 채로 있고, 그 입력은 모두 버려진다.
        AddMargin(static_cast<double>(ahead - 1), tick, arrivalNs);
        return NetInputArrival::TooEarly;
    }

    if (ahead <= -int64{RememberedTicks}) {
        AddMargin(-static_cast<double>(RememberedTicks), tick, arrivalNs);
        return NetInputArrival::TooLate;
    }

    Entry& entry = EntryOf(tick);
    if (entry.received) {
        return NetInputArrival::Duplicate;
    }

    entry.received = true;
    entry.arrivalNs = arrivalNs;
    newest_ = tick > newest_ ? tick : newest_;
    if (ahead > 0) {
        return NetInputArrival::Waiting;
    }

    // 시작하기 전의 tick은 돌린 시각을 모른다. tick의 수로 어림한다.
    const double late = entry.ran
                            ? static_cast<double>(static_cast<int64>(arrivalNs - entry.runNs)) /
                                  static_cast<double>(tickNs_)
                            : static_cast<double>(-ahead);
    AddMargin(-math::Max(late, 0.0), tick, arrivalNs);
    return NetInputArrival::Late;
}

bool NetInputTiming::Run(NetTick tick, uint64 receiveNs) noexcept {
    Entry& entry = EntryOf(tick);
    entry.ran = true;
    entry.runNs = receiveNs;
    lastRun_ = tick;
    if (!entry.received) {
        gaps_ += newest_ > tick ? 1 : 0;
        return false;
    }

    // 같은 frame에서 읽은 것은 수신을 시작한 뒤의 시각을 가질 수 있다. 늦은 것이 아니다.
    const double waited = static_cast<double>(static_cast<int64>(receiveNs - entry.arrivalNs)) /
                          static_cast<double>(tickNs_);
    AddMargin(math::Max(waited, 0.0), tick, receiveNs);
    return true;
}

} // namespace rocks::net
