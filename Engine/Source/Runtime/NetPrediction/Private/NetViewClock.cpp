#include <Core/Math/MathUtility.h>
#include <NetBase/NetTime.h>
#include <NetPrediction/NetViewClock.h>

namespace rocks::net {
namespace {

// 목표를 따라가려고 빠르거나 느리게 가는 정도다. 눈에 띄지 않는 만큼이다.
constexpr double FollowRate = 0.05;

} // namespace

NetViewTime NetViewTime::After(double ticks) const noexcept {
    if (!(ticks > 0.0)) {
        return *this;
    }

    const double sum = fraction + ticks;
    const double whole = math::Floor(sum);
    return {.tick = tick + static_cast<uint64>(whole), .fraction = sum - whole};
}

void NetViewClock::KeepNewest(uint32 count) noexcept {
    if (count >= count_) {
        return;
    }

    const uint32 dropped = count_ - count;
    for (uint32 at = 0; at < count; ++at) {
        samples_[at] = samples_[at + dropped];
    }

    count_ = count;
    isChanged_ = true;
}

void NetViewClock::OnState(NetTick tick, uint64 arrivalNs) noexcept {
    // 한 번에 보낸 것이 여러 패킷이면 가장 먼저 온 것이 그 tick의 때다.
    if (count_ != 0 && tick <= samples_[count_ - 1].tick) {
        return;
    }

    KeepNewest(SampleCount - 1);
    if (count_ == 0) {
        origin_ = {.tick = tick, .ns = arrivalNs};
    }

    samples_[count_++] = {.tick = tick, .ns = arrivalNs};
    isChanged_ = true;
}

double NetViewClock::OffsetOf(const Sample& sample) const noexcept {
    const auto passed = static_cast<double>(static_cast<int64>(sample.ns - origin_.ns));
    return static_cast<double>(sample.tick - origin_.tick) - passed / static_cast<double>(tickNs_);
}

void NetViewClock::Measure(uint32 sendTicks, const NetInterpolationSettings& settings) noexcept {
    const double inTicks = 1.0e6 / static_cast<double>(tickNs_);
    const auto interval = static_cast<double>(sendTicks);
    // 아주 느린 배율에서도 다음 것이 올 때까지는 기다린다.
    most_ = math::Min(math::Max(static_cast<double>(settings.maxDelayMs) * inTicks, interval),
                      interval * MaxDelaySends);
    const auto largest = [this](uint32 first, uint32 last) noexcept {
        double found = OffsetOf(samples_[first]);
        for (uint32 at = first + 1; at < last; ++at) {
            found = math::Max(found, OffsetOf(samples_[at]));
        }

        return found;
    };
    if (count_ > RecentCount) {
        const uint32 recent = count_ - RecentCount;
        if (largest(recent, count_) < largest(0, recent) - most_) {
            KeepNewest(RecentCount);
        }
    }

    // 늦은 정도를 큰 것부터 차례로 둔다. 95번째 백분위는 위에서 count / 20번째다.
    best_ = largest(0, count_);
    double late[SampleCount / 20 + 1] = {};
    const uint32 kept = count_ / 20 + 1;
    for (uint32 at = 0; at < count_; ++at) {
        double value = best_ - OffsetOf(samples_[at]);
        for (uint32 place = 0; place < kept; ++place) {
            if (value > late[place]) {
                const double next = late[place];
                late[place] = value;
                value = next;
            }
        }
    }

    const double least = settings.minDelayMs != 0
                             ? static_cast<double>(settings.minDelayMs) * inTicks
                             : interval * 2.0;
    delay_ = math::Min(math::Max(interval + late[kept - 1], least), most_);
}

void NetViewClock::Update(uint64 tickNs, uint32 sendTicks, uint64 nowNs,
                          const NetInterpolationSettings& settings) noexcept {
    const uint64 elapsed = nowNs > updatedNs_ ? nowNs - updatedNs_ : 0;
    updatedNs_ = nowNs;
    if (tickNs == 0) {
        isPaused_ = true;
        return; // 서버가 멈췄다
    }

    // 다른 빠르기로 온 것은 도착 시각이 뜻을 잃었다. 멈춘 동안에는 마지막 것도 낡는다.
    if (isPaused_) {
        KeepNewest(0);
    } else if (tickNs_ != 0 && tickNs != tickNs_) {
        KeepNewest(1);
    }

    isChanged_ = isChanged_ || tickNs != tickNs_;
    isPaused_ = false;
    tickNs_ = tickNs;

    const double ran = static_cast<double>(elapsed) / static_cast<double>(tickNs_);
    if (count_ == 0) {
        // 멈췄다 풀린 서버가 더 보낼 것이 없을 수 있다. 그래도 밀린 것을 마저 본다.
        time_ = time_.IsValid() ? time_.After(ran) : time_;
        return;
    }

    // 지연은 설정이 바뀌어도 다음 표본에서 맞춘다.
    if (isChanged_) {
        isChanged_ = false;
        Measure(sendTicks, settings);
    }

    const auto sinceOrigin = static_cast<double>(static_cast<int64>(nowNs - origin_.ns));
    const double target = best_ + sinceOrigin / static_cast<double>(tickNs_) - delay_;
    // 처음 것보다 앞을 볼 일은 없다.
    const auto targetTime = [&]() noexcept {
        const double whole = math::Floor(target);
        const auto back = static_cast<uint64>(math::Max(-whole, 0.0));
        const NetTick base =
            whole >= 0.0 ? origin_.tick + static_cast<uint64>(whole)
                         : NetTick(origin_.tick.value > back + 1 ? origin_.tick.value - back : 1);
        return NetViewTime{.tick = base, .fraction = target - whole};
    };
    if (!time_.IsValid()) {
        time_ = targetTime();
        return;
    }

    const double behind = target - (time_.Since(origin_.tick) + ran);
    if (behind > most_) {
        time_ = targetTime();
    } else if (behind >= -most_) {
        time_ =
            time_.After(ran + math::Min(math::Max(behind, -ran * FollowRate), ran * FollowRate));
    }
}

} // namespace rocks::net
