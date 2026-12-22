#include <NetTransport/NetSendBudget.h>

#include <NetTransport/NetProtocol.h>

namespace rocks::net {
namespace {

constexpr double BudgetNanosecondsPerSecond = 1e9;
constexpr double BudgetPercentScale = 100.0;
// 멈췄다 돌아온 한 번이 몇 초 치를 쏟아 내지 않게 한다.
constexpr double BudgetMinimumIntervalNs = 1e6;
constexpr double BudgetMaximumIntervalNs = 1e8;
constexpr double BudgetIntervalWeight = 0.125;
constexpr double BudgetBurstIntervals = 2.0;
constexpr double BudgetDebtCapacities = 2.0;

double ClampInterval(double value) noexcept {
    value = value < BudgetMinimumIntervalNs ? BudgetMinimumIntervalNs : value;
    return value > BudgetMaximumIntervalNs ? BudgetMaximumIntervalNs : value;
}

double Fill(double tokens, double added, double capacity) noexcept {
    tokens += added;
    return tokens < capacity ? tokens : capacity;
}

} // namespace

void NetSendBudget::Refill(uint64 nowNs, uint32 bytesPerSecond, uint32 messagePercent) noexcept {
    const double rate = static_cast<double>(bytesPerSecond) / BudgetNanosecondsPerSecond;
    const double share = static_cast<double>(messagePercent) / BudgetPercentScale;
    // 첫 송신은 상한까지 찬 채로 시작한다.
    double elapsed = BudgetMaximumIntervalNs;
    if (lastNs_ != 0) {
        elapsed = nowNs > lastNs_ ? static_cast<double>(nowNs - lastNs_) : 0.0;
        elapsed = elapsed < BudgetMaximumIntervalNs ? elapsed : BudgetMaximumIntervalNs;
    }

    if (elapsed > 0.0) {
        const double interval = ClampInterval(elapsed);
        intervalNs_ = lastNs_ == 0 ? BudgetMinimumIntervalNs
                                   : intervalNs_ + (interval - intervalNs_) * BudgetIntervalWeight;
    }

    lastNs_ = nowNs;
    const double burst = rate * intervalNs_ * BudgetBurstIntervals;
    const double packet = static_cast<double>(NetMaxDatagramBytes);
    const double capacity = burst > packet ? burst : packet;
    maximumDebt_ = -capacity * BudgetDebtCapacities;
    total_ = Fill(total_, rate * elapsed, capacity);
    const double messageCapacity = burst * share > packet ? burst * share : packet;
    messages_ = Fill(messages_, rate * share * elapsed, messageCapacity);
}

} // namespace rocks::net
