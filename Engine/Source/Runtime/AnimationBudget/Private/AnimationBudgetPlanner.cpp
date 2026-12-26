#include "AnimationBudgetPlanner.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 압박이 낮을 때 간격을 다시 바꾸기까지 기다리는 프레임 수다(UE의 상수).
constexpr float RelaxedStateChangeFrames = 4.0f;

// 압박이 aggressivePressure를 이만큼 넘으면 가장 세게 줄인다(UE의 상수).
constexpr float AggressivePressureRange = 2.0f;

// 평균 비용의 바닥이다(ms). 비용이 모두 0으로 재어져도 나눌 수 있게 한다.
constexpr float MinBudgetWorkUnitMs = 0.0001f;

// 중요한 것이 앞이다. 번호가 저마다 달라서 순서가 하나로 정해진다.
struct MoreImportantBudgetEntry {
    Span<AnimationBudgetEntry> entries;

    bool operator()(uint32 left, uint32 right) const noexcept {
        const AnimationBudgetEntry& a = entries[left];
        const AnimationBudgetEntry& b = entries[right];
        if (a.priority.neverSkip != b.priority.neverSkip) {
            return a.priority.neverSkip;
        }

        if (a.priority.significance != b.priority.significance) {
            return a.priority.significance > b.priority.significance;
        }

        return a.frameOffset < b.frameOffset;
    }
};

// 2에서 maxRate까지 alpha에 비례하는 간격이다.
int32 SlopedBudgetRate(float alpha, float maxRate, int32 limit) noexcept {
    const float rate = math::Lerp(2.0f, math::Max(maxRate, 2.0f), math::Min(alpha, 1.0f));
    return math::Min(math::FloorToInt32(rate + 0.5f), limit);
}

} // namespace

Result<void> AnimationBudgetPlanner::Reserve(size_t count) noexcept {
    if (count <= order_.Size()) {
        return Result<void>::Success();
    }

    if (auto resized = scratch_.TryResize(count); !resized) {
        return resized;
    }

    return order_.TryResize(count);
}

void AnimationBudgetPlanner::Reset() noexcept {
    planned_ = 0;
    fullEnd_ = 0;
    workUnitMs_ = -1.0f;
    pressure_ = 0.0f;
    isEmergency_ = false;
    reducedWorkWait_ = 0;
}

AnimationBudgetStats AnimationBudgetPlanner::Plan(Span<AnimationBudgetEntry> entries,
                                                  const Frame& frame) noexcept {
    // Reserve가 앞서야 한다.
    ROCKS_ASSERT(entries.Size() <= order_.Size());

    AnimationBudgetStats stats;
    Collect(entries, frame);
    Distribute(entries, frame, stats);
    GatherGroups(entries);
    Schedule(entries, frame);
    UpdateReducedWork(entries, frame);

    for (const AnimationBudgetEntry& entry : entries) {
        stats.evaluated += entry.evaluatesPose ? 1 : 0;
        stats.reducedWork += entry.reducedWork ? 1 : 0;
    }

    for (uint32 rank = 0; rank < planned_; ++rank) {
        const AnimationBudgetEntry& entry = entries[order_[rank]];
        if (entry.rate <= 1) {
            ++stats.fullRate;
        } else if (entry.interpolates) {
            ++stats.interpolated;
        } else {
            ++stats.skipping;
        }
    }

    stats.planned = planned_;
    stats.workUnitMs = math::Max(workUnitMs_, 0.0f);
    stats.pressure = pressure_;
    stats.isEmergency = isEmergency_;
    return stats;
}

void AnimationBudgetPlanner::Collect(Span<AnimationBudgetEntry> entries,
                                     const Frame& frame) noexcept {
    planned_ = 0;
    uint32 offScreen = 0;
    const uint32 count = static_cast<uint32>(entries.Size());
    for (uint32 index = 0; index < count; ++index) {
        AnimationBudgetEntry& entry = entries[index];
        entry.isPlanned = entry.presence == AnimationBudgetPresence::OnScreen;
        if (entry.isPlanned) {
            order_[planned_++] = index;
        } else if (entry.presence == AnimationBudgetPresence::OffScreen &&
                   entry.leader == AnimationBudgetEntry::NoLeader) {
            scratch_[offScreen++] = index;
        }
    }

    const MoreImportantBudgetEntry moreImportant{entries};
    const uint32 limit = static_cast<uint32>(frame.parameters.maxOffScreenComponents);
    if (offScreen > limit) {
        algo::Sort(scratch_.View().Left(offScreen), moreImportant);
        offScreen = limit;
    }

    for (uint32 rank = 0; rank < offScreen; ++rank) {
        entries[scratch_[rank]].isPlanned = true;
        order_[planned_++] = scratch_[rank];
    }

    // 화면 밖의 follower는 자리를 차지하지 않고 leader를 따라 들어간다.
    for (uint32 index = 0; index < count && offScreen > 0; ++index) {
        AnimationBudgetEntry& entry = entries[index];
        if (!entry.isPlanned && entry.presence == AnimationBudgetPresence::OffScreen &&
            entry.leader != AnimationBudgetEntry::NoLeader && entries[entry.leader].isPlanned) {
            entry.isPlanned = true;
            order_[planned_++] = index;
        }
    }

    algo::Sort(order_.View().Left(planned_), moreImportant);

    // 이번에 정한 것만 남게 지난 결과를 지운다. 배분에 들지 않은 것은 다시 들어올 때 간격을 바로
    // 바꿀 수 있어야 한다.
    for (AnimationBudgetEntry& entry : entries) {
        entry.evaluatesPose = false;
        entry.blend = 1.0f;
        if (entry.presence != AnimationBudgetPresence::OnScreen) {
            entry.stateChangeWait = -1;
        } else if (entry.stateChangeWait >= 0) {
            --entry.stateChangeWait;
        }
    }
}

void AnimationBudgetPlanner::Distribute(Span<AnimationBudgetEntry> entries, const Frame& frame,
                                        AnimationBudgetStats& stats) noexcept {
    const AnimationBudgetParameters& parameters = frame.parameters;
    if (workUnitMs_ < 0.0f) {
        workUnitMs_ = parameters.initialWorkUnitMs;
    }

    fullEnd_ = 0;
    if (planned_ == 0) {
        pressure_ =
            math::FInterpTo(pressure_, 0.0f, frame.deltaSeconds, parameters.pressureSmoothingSpeed);
        return;
    }

    const auto costOf = [&](uint32 rank) noexcept {
        const AnimationBudgetEntry& entry = entries[order_[rank]];
        return entry.isMeasured ? entry.costMs : parameters.initialWorkUnitMs;
    };

    float totalMs = 0.0f;
    uint32 neverSkipCount = 0;
    uint32 prefersInterpolationCount = 0;
    for (uint32 rank = 0; rank < planned_; ++rank) {
        const AnimationBudgetPriority& priority = entries[order_[rank]].priority;
        totalMs += costOf(rank);
        if (priority.neverSkip) {
            ++neverSkipCount;
        } else if (priority.prefersInterpolation) {
            ++prefersInterpolationCount;
        }
    }

    const float count = static_cast<float>(planned_);
    workUnitMs_ = math::Max(math::FInterpTo(workUnitMs_, totalMs / count, frame.deltaSeconds,
                                            parameters.workUnitSmoothingSpeed),
                            MinBudgetWorkUnitMs);

    const float budget = math::Max((parameters.budgetMs - frame.externalMs) / workUnitMs_,
                                   count * parameters.minQuality);
    const float excess = math::Max(0.0f, count - budget);
    stats.workUnitBudget = budget;

    // 매 프레임 계산하는 수다. 평균이 아니라 그 컴포넌트들이 실제로 쓰는 시간을 뺀다.
    const float full = math::Clamp(budget - excess * parameters.fullRateFalloff,
                                   static_cast<float>(neverSkipCount), count);
    fullEnd_ = static_cast<uint32>(full);
    float fullMs = 0.0f;
    for (uint32 rank = 0; rank < fullEnd_; ++rank) {
        fullMs += costOf(rank);
    }

    const float fullUnits = math::Min(fullMs / workUnitMs_, full);
    float remainingBudget = math::Max(0.0f, budget - fullUnits);
    float remainingUnits = math::Max(0.0f, count - fullUnits);

    // 보간하는 수다.
    const float reserved = math::Min(static_cast<float>(parameters.maxInterpolatedComponents),
                                     static_cast<float>(prefersInterpolationCount));
    const float interpolated =
        math::Min(math::Max(remainingBudget - excess * parameters.interpolationFalloff, reserved),
                  remainingUnits);
    const uint32 interpolatedEnd =
        math::Min(fullEnd_ + static_cast<uint32>(interpolated), planned_);
    const float interpolatedCost = interpolated * parameters.interpolationCost;
    remainingBudget = math::Max(0.0f, remainingBudget - interpolatedCost);
    remainingUnits = math::Max(0.0f, remainingUnits - interpolatedCost);

    // 나머지에 평균 간격(남은 수 / 남은 예산)을 주되, 넓이를 지키면서 2에서 그 두 배까지 기울인다.
    const float averageRate = math::Max(1.0f, remainingUnits / math::Max(remainingBudget, 1.0f));
    const float maxRate =
        math::Min(math::Ceil(averageRate * 2.0f), static_cast<float>(parameters.maxSkipRate));
    const float skippingUnits = remainingUnits > 0.0f ? remainingUnits : 1.0f;

    for (uint32 rank = 0; rank < planned_; ++rank) {
        AnimationBudgetEntry& entry = entries[order_[rank]];
        if (rank < fullEnd_) {
            entry.desiredRate = 1;
            entry.desiredInterpolates = false;
        } else if (rank < interpolatedEnd) {
            const float alpha = static_cast<float>(rank - fullEnd_) / interpolated;
            entry.desiredRate = SlopedBudgetRate(
                alpha, static_cast<float>(parameters.interpolationMaxRate), parameters.maxSkipRate);
            entry.desiredInterpolates = true;
        } else {
            const float alpha = static_cast<float>(rank - interpolatedEnd) / skippingUnits;
            entry.desiredRate = SlopedBudgetRate(alpha, maxRate, parameters.maxSkipRate);
            entry.desiredInterpolates = false;
        }
    }

    // 이보다 큰 압박은 하는 일이 같다. 예산이 0일 때 무한대가 되어 내려오지 않는 것을 막는다.
    const float maxPressure =
        2.0f * math::Max(parameters.emergencyPressure,
                         parameters.aggressivePressure + AggressivePressureRange);
    const float pressure = budget * maxPressure > count ? count / budget : maxPressure;
    pressure_ =
        math::FInterpTo(pressure_, pressure, frame.deltaSeconds, parameters.pressureSmoothingSpeed);
}

void AnimationBudgetPlanner::GatherGroups(Span<AnimationBudgetEntry> entries) noexcept {
    for (uint32 rank = 0; rank < planned_; ++rank) {
        const AnimationBudgetEntry& entry = entries[order_[rank]];
        if (entry.leader == AnimationBudgetEntry::NoLeader) {
            continue;
        }

        ROCKS_ASSERT(entry.leader < entries.Size());
        AnimationBudgetEntry& leader = entries[entry.leader];
        ROCKS_ASSERT(leader.leader == AnimationBudgetEntry::NoLeader && leader.isPlanned);
        if (entry.desiredRate < leader.desiredRate) {
            leader.desiredRate = entry.desiredRate;
            leader.desiredInterpolates = entry.desiredInterpolates;
        } else if (entry.desiredRate == leader.desiredRate) {
            leader.desiredInterpolates |= entry.desiredInterpolates;
        }

        leader.poseRequested |= entry.poseRequested;
    }
}

void AnimationBudgetPlanner::Schedule(Span<AnimationBudgetEntry> entries,
                                      const Frame& frame) noexcept {
    const int32 stateChangeFrames = static_cast<int32>(
        math::Lerp(RelaxedStateChangeFrames, static_cast<float>(frame.parameters.stateChangeFrames),
                   PressureAlpha(frame.parameters)));

    for (uint32 rank = 0; rank < planned_; ++rank) {
        AnimationBudgetEntry& entry = entries[order_[rank]];
        if (entry.leader != AnimationBudgetEntry::NoLeader) {
            continue;
        }

        if (entry.desiredRate == 1) {
            entry.rate = 1;
            entry.interpolates = false;
        }

        const bool isOnScreen = entry.presence == AnimationBudgetPresence::OnScreen;
        const auto phaseOf = [&]() noexcept {
            return static_cast<int32>((frame.index + entry.frameOffset) %
                                      static_cast<uint64>(entry.rate));
        };

        // 화면에 막 들어온 것은 오래된 pose에서 옮겨 가지 않고 새 pose를 바로 보인다.
        const bool snaps = entry.poseRequested || (isOnScreen && !entry.wasOnScreen);
        entry.evaluatesPose = snaps || phaseOf() == 0;
        if (entry.evaluatesPose && entry.stateChangeWait < 0) {
            entry.rate = entry.desiredRate;
            entry.interpolates = entry.desiredInterpolates;
            entry.stateChangeWait = stateChangeFrames;
        }

        if (entry.interpolates && isOnScreen && !snaps) {
            entry.blend = 1.0f / static_cast<float>(entry.rate - phaseOf());
        }

        if (entry.evaluatesPose) {
            entry.poseRequested = false;
        }
    }

    for (uint32 rank = 0; rank < planned_; ++rank) {
        AnimationBudgetEntry& entry = entries[order_[rank]];
        if (entry.leader == AnimationBudgetEntry::NoLeader) {
            continue;
        }

        const AnimationBudgetEntry& leader = entries[entry.leader];
        entry.rate = leader.rate;
        entry.desiredRate = leader.desiredRate;
        entry.interpolates = leader.interpolates;
        entry.desiredInterpolates = leader.desiredInterpolates;
        entry.stateChangeWait = leader.stateChangeWait;
        entry.evaluatesPose = leader.evaluatesPose;
        entry.blend = leader.blend;
        entry.poseRequested &= !leader.evaluatesPose;
    }
}

void AnimationBudgetPlanner::UpdateReducedWork(Span<AnimationBudgetEntry> entries,
                                               const Frame& frame) noexcept {
    const AnimationBudgetParameters& parameters = frame.parameters;
    const float emergencyEnd = parameters.emergencyPressure - parameters.reducedWorkHysteresis;
    isEmergency_ = pressure_ >= (isEmergency_ ? emergencyEnd : parameters.emergencyPressure);

    for (AnimationBudgetEntry& entry : entries) {
        const bool isOnScreen = entry.presence == AnimationBudgetPresence::OnScreen;
        const bool mayReduce = entry.priority.allowReducedWork && !entry.priority.neverSkip;
        entry.wasOnScreen = isOnScreen;
        if (!entry.canReduceWork) {
            continue;
        }

        if (entry.reducedWork) {
            const bool isForbidden =
                !mayReduce && (entry.priority.neverSkip || !entry.reducedInEmergency);
            const bool isBack = entry.reducedOffScreen && isOnScreen;
            if (isForbidden || (isBack && pressure_ <= parameters.reducedWorkPressure)) {
                entry.reducedWork = false;
                entry.reducedInEmergency = false;
            }

            if (isBack) {
                entry.reducedOffScreen = false;
            }
        } else if (mayReduce && entry.presence == AnimationBudgetPresence::OffScreen) {
            entry.reducedWork = true;
            entry.reducedOffScreen = true;
        }
    }

    if (--reducedWorkWait_ > 0) {
        return;
    }

    const float alpha = PressureAlpha(parameters);
    const uint32 limit = static_cast<uint32>(
        math::Lerp(1.0f, static_cast<float>(parameters.reducedWorkMaxPerStep), alpha));
    uint32 changed = isEmergency_ ? 0 : RestoreWork(entries, limit, true);
    if (pressure_ < parameters.reducedWorkPressure - parameters.reducedWorkHysteresis) {
        RestoreWork(entries, limit - changed, false);
    } else if (pressure_ > parameters.reducedWorkPressure) {
        for (uint32 rank = planned_; rank > fullEnd_ && changed < limit; --rank) {
            AnimationBudgetEntry& entry = entries[order_[rank - 1]];
            const bool isAllowed = entry.priority.allowReducedWork || isEmergency_;
            if (!isAllowed || entry.priority.neverSkip || entry.reducedWork ||
                !entry.canReduceWork) {
                continue;
            }

            entry.reducedWork = true;
            entry.reducedInEmergency = !entry.priority.allowReducedWork;
            ++changed;
        }
    }

    reducedWorkWait_ =
        static_cast<int32>(math::Lerp(static_cast<float>(parameters.reducedWorkMaxFrames),
                                      static_cast<float>(parameters.reducedWorkMinFrames), alpha));
}

uint32 AnimationBudgetPlanner::RestoreWork(Span<AnimationBudgetEntry> entries, uint32 limit,
                                           bool onlyEmergency) noexcept {
    uint32 found = 0;
    const uint32 count = static_cast<uint32>(entries.Size());
    for (uint32 index = 0; index < count; ++index) {
        const AnimationBudgetEntry& entry = entries[index];
        const bool isWanted = entry.reducedWork && entry.canReduceWork &&
                              entry.presence != AnimationBudgetPresence::OffScreen;
        if (isWanted && (!onlyEmergency || entry.reducedInEmergency)) {
            scratch_[found++] = index;
        }
    }

    if (found > limit) {
        algo::Sort(scratch_.View().Left(found), MoreImportantBudgetEntry{entries});
        found = limit;
    }

    for (uint32 rank = 0; rank < found; ++rank) {
        AnimationBudgetEntry& entry = entries[scratch_[rank]];
        entry.reducedWork = false;
        entry.reducedOffScreen = false;
        entry.reducedInEmergency = false;
    }

    return found;
}

float AnimationBudgetPlanner::PressureAlpha(
    const AnimationBudgetParameters& parameters) const noexcept {
    return math::Clamp((pressure_ - parameters.aggressivePressure) / AggressivePressureRange, 0.0f,
                       1.0f);
}

} // namespace rocks
