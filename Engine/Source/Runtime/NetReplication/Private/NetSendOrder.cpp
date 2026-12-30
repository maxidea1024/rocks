#include "NetSendOrder.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <Platform/Fatal.h>

namespace rocks::net {

uint32 NetSendInterval(const NetSendSettings& settings, uint32 minInterval, uint8 distance,
                       bool usesDistance) noexcept {
    uint32 interval = minInterval > 1 ? minInterval : 1;
    if (usesDistance) {
        const double share = distance / 255.0;
        // 1이면 반경 밖에서 떠나기를 기다리는 것까지 모두 든다.
        const auto isWithin = [share](double limit) noexcept {
            return share < limit || limit >= 1.0;
        };
        const uint32 stage = isWithin(settings.nearShare) ? 0 : isWithin(settings.midShare) ? 1 : 2;
        interval = settings.intervals[stage] > interval ? settings.intervals[stage] : interval;
    }

    return interval;
}

namespace {

// 0이거나 음수면 기다릴수록 나아지지 않고, 비가 크면 회선이 밀린 동안 끝내 가지 못한다. 셀 수 없는
// 값은 가장 낮은 것으로 친다.
double ClampWeight(double weight) noexcept {
    constexpr double Lowest = 0.01;
    constexpr double Highest = 100.0;
    weight = weight > Lowest ? weight : Lowest;
    return weight < Highest ? weight : Highest;
}

} // namespace

double WeightOf(const NetSendSettings& settings, const NetSendScore& of) noexcept {
    constexpr double FarShare = 0.25;
    constexpr double OwnerFactor = 2.0;
    double weight = double{of.priority} * (1.0 - (1.0 - FarShare) * of.distance / 255.0);
    weight *= of.isOwned ? OwnerFactor : 1.0;
    weight *= of.isNew ? settings.createBoost : 1.0;
    weight *= of.hasReliable ? settings.rpcBoost : 1.0;
    return ClampWeight(weight);
}

double ScoreOf(const NetSendSettings& settings, const NetSendScore& of, double weight) noexcept {
    const double wait = NetWaitedPasses(of.waited, of.interval);
    const double starve = settings.starvePasses;
    return ClampWeight(weight) * (wait > starve ? wait * wait / starve : wait);
}

NetSendQueue::NetSendQueue() noexcept : entries_(NetAllocator()), setAside_(NetAllocator()) {
}

Result<void> NetSendQueue::TryReserve(usize count) noexcept {
    auto reserved = entries_.TryReserve(count);
    return reserved ? setAside_.TryReserve(count) : Move(reserved);
}

void NetSendQueue::Add(uint32 index, double score, uint32 revision) noexcept {
    ROCKS_ASSERT(index < count_);
    if (entries_.Size() == entries_.Capacity()) {
        platform::Fatal("NetSendQueue was given more objects than were reserved");
    }

    // 순번마다 시작하는 번호가 하나씩 밀린다.
    const uint32 turn = (index + (count_ - revision % count_)) % count_;
    (void)entries_.TryPushBack(Entry{.score = score, .turn = turn, .index = index});
}

void NetSendQueue::Build() noexcept {
    algo::MakeHeap(entries_.View(), Later{});
}

uint32 NetSendQueue::Pop() noexcept {
    ROCKS_ASSERT(!entries_.IsEmpty());
    algo::PopHeap(entries_.View(), Later{});
    last_ = entries_[entries_.Size() - 1];
    (void)entries_.TryPopBack();
    return last_.index;
}

void NetSendQueue::SetAside() noexcept {
    (void)setAside_.TryPushBack(last_);
}

void NetSendQueue::ReturnSetAside() noexcept {
    for (const Entry& entry : setAside_) {
        (void)entries_.TryPushBack(entry);
        algo::PushHeap(entries_.View(), Later{});
    }

    setAside_.Clear();
}

} // namespace rocks::net
