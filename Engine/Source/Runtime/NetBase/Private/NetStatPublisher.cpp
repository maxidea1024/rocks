#include <NetBase/NetStatPublisher.h>

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>
#include <TraceCapture/TraceCounter.h>

namespace rocks::net {
namespace {

constexpr double NanosecondsPerSecond = 1e9;
constexpr double MedianFraction = 0.5;
constexpr double HighFraction = 0.95;

// 이름이 정적으로 정해져 host 값으로 합칠 수 있는 범위다.
bool IsAggregatedScope(NetStatScope scope) noexcept {
    switch (scope) {
    case NetStatScope::Host:
    case NetStatScope::Lane:
    case NetStatScope::Connection:
    case NetStatScope::Queue:
    case NetStatScope::Fleet:
        return true;
    case NetStatScope::Schema:
    case NetStatScope::Rpc:
    case NetStatScope::Filter:
        break;
    }

    return false;
}

// 정렬한 값의 분위다(가장 가까운 순위). values는 비어 있지 않다.
double SortedQuantile(Span<const double> values, double fraction) noexcept {
    const usize rank = static_cast<usize>(fraction * static_cast<double>(values.Size() - 1) + 0.5);
    return values[rank];
}

} // namespace

NetStatPublisher::NetStatPublisher() noexcept
    : blocks_(NetAllocator()), counters_(NetAllocator()), histogramSlots_(NetAllocator()),
      readings_(NetAllocator()), history_(NetAllocator()), tracedGauges_(NetAllocator()),
      histograms_(NetAllocator()), scratch_(NetAllocator()) {
}

NetStatPublisher::~NetStatPublisher() noexcept {
    host_.attached_ = false;
    for (NetStatBlock* block : blocks_) {
        block->attached_ = false;
    }

    for (uint32 index = 0; index < statCount_; ++index) {
        if (tracedGauges_[index] != 0.0) {
            NetStatRegistry::ValueTrace(index, role_).AddFloat(-tracedGauges_[index]);
        }
    }
}

Result<void> NetStatPublisher::TryInitialize(const NetStatPublisherDesc& desc) noexcept {
    if (statCount_ != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const uint32 count = NetStatRegistry::Count();
    uint32 histogramCount = 0;
    if (auto slots = histogramSlots_.TryResize(count); !slots) {
        return slots;
    }

    for (uint32 index = 0; index < count; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        const bool histogram =
            stat.Kind() == NetStatKind::Histogram && IsAggregatedScope(stat.Scope());
        histogramSlots_[index] = histogram ? histogramCount++ : NetStatUnregistered;
    }

    if (auto resized = counters_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = readings_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = history_.TryResize(usize{count} * desc.historyCount); !resized) {
        return resized;
    }

    if (auto resized = tracedGauges_.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = histograms_.TryResize(histogramCount); !resized) {
        return resized;
    }

    if (auto ready = host_.TryInitialize(NetStatScope::Host); !ready) {
        return ready;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (histogramSlots_[index] == NetStatUnregistered) {
            continue;
        }

        HistogramState& state = histograms_[histogramSlots_[index]];
        const double bound = NetHistogramFirstBound(NetStatRegistry::At(index).Unit());
        state.retired.firstBound = bound;
        state.last.firstBound = bound;
        state.baseline.firstBound = bound;
    }

    host_.attached_ = true;
    role_ = desc.role;
    historyCount_ = desc.historyCount;
    usesTrace_ = desc.usesTrace;
    SetInterval(desc.intervalMs);
    statCount_ = count;
    SetDetail(desc.detail);
    return Result<void>::Success();
}

Result<void> NetStatPublisher::TryAttach(NetStatBlock& block) noexcept {
    if (!IsAggregatedScope(block.Scope()) || block.Scope() == NetStatScope::Host) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (block.attached_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 발행이 할당하지 않도록 정렬 자리를 미리 늘린다. 늘어난 뒤 다음 할당이 실패해도 남는 자리일
    // 뿐이다.
    if (auto resized = scratch_.TryResize(blocks_.Size() + 1); !resized) {
        return resized;
    }

    if (auto pushed = blocks_.TryPushBack(&block); !pushed) {
        return pushed;
    }

    block.attached_ = true;
    block.SetDetail(detail_);
    return Result<void>::Success();
}

void NetStatPublisher::Detach(NetStatBlock& block) noexcept {
    const usize position = blocks_.Find(&block);
    if (position == IndexNone) {
        return;
    }

    for (uint32 index = 0; index < statCount_; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (stat.Scope() != block.Scope()) {
            continue;
        }

        if (stat.Kind() == NetStatKind::Counter) {
            counters_[index].retired += block.Total(stat);
        } else if (stat.Kind() == NetStatKind::Histogram) {
            histograms_[histogramSlots_[index]].retired.Merge(block.Distribution(stat));
        }
    }

    (void)blocks_.TryRemoveAtSwap(position);
    block.attached_ = false;
    block.Clear();
}

bool NetStatPublisher::Update(uint64 nowNs) noexcept {
    if (!started_) {
        started_ = true;
        lastPublishNs_ = nowNs;
        return false;
    }

    if (nowNs < lastPublishNs_ || nowNs - lastPublishNs_ < intervalNs_) {
        return false;
    }

    // 늦게 불려도 실제로 지난 시간으로 나눈다. 밀린 간격을 여러 번 나눠 내지 않는다.
    Publish(static_cast<double>(nowNs - lastPublishNs_) / NanosecondsPerSecond);
    lastPublishNs_ = nowNs;
    return true;
}

void NetStatPublisher::Publish(double seconds) noexcept {
    for (uint32 index = 0; index < statCount_; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (!IsAggregatedScope(stat.Scope())) {
            continue;
        }

        NetStatReading reading;
        switch (stat.Kind()) {
        case NetStatKind::Counter:
            reading = PublishCounter(stat, seconds);
            break;
        case NetStatKind::Gauge:
            reading =
                stat.Scope() == NetStatScope::Host ? PublishHostGauge(stat) : PublishGauges(stat);
            break;
        case NetStatKind::Histogram:
            reading = PublishHistogram(stat);
            break;
        }

        readings_[index] = reading;
        if (historyCount_ != 0) {
            history_[usize{index} * historyCount_ + nextSample_] =
                NetStatSample{static_cast<float>(reading.value), static_cast<float>(reading.high)};
        }
    }

    if (historyCount_ != 0) {
        nextSample_ = (nextSample_ + 1) % historyCount_;
        sampleCount_ += sampleCount_ < historyCount_ ? 1 : 0;
    }
}

void NetStatPublisher::TraceLevels(const NetStat& stat, const NetStatReading& reading) noexcept {
    if (usesTrace_) {
        NetStatRegistry::ValueTrace(stat.Index(), role_).SetFloat(reading.value);
        NetStatRegistry::HighTrace(stat.Index(), role_).SetFloat(reading.high);
    }
}

NetStatReading NetStatPublisher::PublishCounter(const NetStat& stat, double seconds) noexcept {
    CounterState& state = counters_[stat.Index()];
    const uint64 sum = SumCounter(stat);
    const uint64 added = sum - state.last;
    state.last = sum;
    if (usesTrace_) {
        NetStatRegistry::ValueTrace(stat.Index(), role_).Add(static_cast<int64>(added));
    }

    NetStatReading reading;
    reading.total = sum - state.baseline;
    reading.value = static_cast<double>(added) / seconds;
    reading.high = reading.value;
    reading.maximum = reading.value;
    return reading;
}

NetStatReading NetStatPublisher::PublishHostGauge(const NetStat& stat) noexcept {
    // 같은 역할의 host가 여럿이면 Trace에는 합이 보이도록 바뀐 만큼만 더한다.
    const double value = host_.Value(stat);
    double& traced = tracedGauges_[stat.Index()];
    if (usesTrace_ && value != traced) {
        NetStatRegistry::ValueTrace(stat.Index(), role_).AddFloat(value - traced);
        traced = value;
    }

    NetStatReading reading;
    reading.value = value;
    reading.high = value;
    reading.maximum = value;
    reading.instances = host_.HasValue(stat) ? 1 : 0;
    return reading;
}

NetStatReading NetStatPublisher::PublishGauges(const NetStat& stat) noexcept {
    usize count = 0;
    for (const NetStatBlock* block : blocks_) {
        if (block->Scope() == stat.Scope() && block->HasValue(stat)) {
            scratch_[count++] = block->Value(stat);
        }
    }

    NetStatReading reading;
    if (count != 0) {
        const Span<double> values = scratch_.View().Left(count);
        algo::Sort(values);
        reading.value = SortedQuantile(values, MedianFraction);
        reading.high = SortedQuantile(values, HighFraction);
        reading.maximum = values.Last();
        reading.instances = static_cast<uint32>(count);
    }

    TraceLevels(stat, reading);
    return reading;
}

NetStatReading NetStatPublisher::PublishHistogram(const NetStat& stat) noexcept {
    HistogramState& state = histograms_[histogramSlots_[stat.Index()]];
    const NetHistogram sum = SumHistogram(stat);
    const NetHistogram window = sum.Since(state.last);
    state.last = sum;

    NetStatReading reading;
    reading.total = sum.Count() - state.baseline.Count();
    reading.value = window.Quantile(MedianFraction);
    reading.high = window.Quantile(HighFraction);
    reading.maximum = window.maximum;
    TraceLevels(stat, reading);
    return reading;
}

NetStatReading NetStatPublisher::Read(const NetStat& stat) const noexcept {
    return Tracks(stat) ? readings_[stat.Index()] : NetStatReading{};
}

uint64 NetStatPublisher::Total(const NetStat& stat) const noexcept {
    if (!Tracks(stat) || stat.Kind() != NetStatKind::Counter) {
        return 0;
    }

    return SumCounter(stat) - counters_[stat.Index()].baseline;
}

NetHistogram NetStatPublisher::Distribution(const NetStat& stat) const noexcept {
    const HistogramState* state = FindHistogram(stat);
    const NetHistogram sum = LifetimeDistribution(stat);
    return state == nullptr || state->baseline.Count() == 0 ? sum : sum.Since(state->baseline);
}

uint64 NetStatPublisher::LifetimeTotal(const NetStat& stat) const noexcept {
    return Tracks(stat) && stat.Kind() == NetStatKind::Counter ? SumCounter(stat) : 0;
}

NetHistogram NetStatPublisher::LifetimeDistribution(const NetStat& stat) const noexcept {
    if (FindHistogram(stat) != nullptr) {
        return SumHistogram(stat);
    }

    NetHistogram empty;
    empty.firstBound = NetHistogramFirstBound(stat.Unit());
    return empty;
}

NetStatSample NetStatPublisher::Sample(const NetStat& stat, uint32 age) const noexcept {
    if (!Tracks(stat) || age >= sampleCount_) {
        return NetStatSample{};
    }

    const uint32 slot = (nextSample_ + historyCount_ - 1 - age) % historyCount_;
    return history_[usize{stat.Index()} * historyCount_ + slot];
}

void NetStatPublisher::Reset() noexcept {
    for (uint32 index = 0; index < statCount_; ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (!IsAggregatedScope(stat.Scope())) {
            continue;
        }

        if (stat.Kind() == NetStatKind::Counter) {
            counters_[index].baseline = SumCounter(stat);
        } else if (stat.Kind() == NetStatKind::Histogram) {
            histograms_[histogramSlots_[index]].baseline = SumHistogram(stat);
        }

        readings_[index].total = 0;
    }
}

void NetStatPublisher::SetDetail(uint8 tier) noexcept {
    detail_ = tier;
    host_.SetDetail(tier);
    for (NetStatBlock* block : blocks_) {
        block->SetDetail(tier);
    }
}

void NetStatPublisher::SetInterval(uint32 intervalMs) noexcept {
    intervalNs_ = NetMsToNs(intervalMs == 0 ? NetStatDefaultIntervalMs : intervalMs);
}

bool NetStatPublisher::Tracks(const NetStat& stat) const noexcept {
    return stat.Index() < statCount_ && IsAggregatedScope(stat.Scope());
}

const NetStatPublisher::HistogramState*
NetStatPublisher::FindHistogram(const NetStat& stat) const noexcept {
    if (!Tracks(stat) || stat.Kind() != NetStatKind::Histogram) {
        return nullptr;
    }

    return &histograms_[histogramSlots_[stat.Index()]];
}

uint64 NetStatPublisher::SumCounter(const NetStat& stat) const noexcept {
    uint64 sum = counters_[stat.Index()].retired;
    if (stat.Scope() == NetStatScope::Host) {
        return sum + host_.Total(stat);
    }

    for (const NetStatBlock* block : blocks_) {
        if (block->Scope() == stat.Scope()) {
            sum += block->Total(stat);
        }
    }

    return sum;
}

NetHistogram NetStatPublisher::SumHistogram(const NetStat& stat) const noexcept {
    NetHistogram sum = histograms_[histogramSlots_[stat.Index()]].retired;
    if (stat.Scope() == NetStatScope::Host) {
        sum.Merge(host_.Distribution(stat));
        return sum;
    }

    for (const NetStatBlock* block : blocks_) {
        if (block->Scope() == stat.Scope()) {
            sum.Merge(block->Distribution(stat));
        }
    }

    return sum;
}

} // namespace rocks::net
