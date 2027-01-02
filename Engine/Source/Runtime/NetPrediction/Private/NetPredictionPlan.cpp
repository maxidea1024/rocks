#include <NetPrediction/NetPredictionPlan.h>

#include <Core/Math/MathUtility.h>

namespace rocks::net {

void NetPredictionPlan::SetSettings(const NetPredictionSettings& settings) noexcept {
    settings_ = settings;
    settings_.maxResimTicks = math::Min(settings.maxResimTicks, MostResimTicks);
}

uint32 NetPredictionPlan::Begin(NetTick tick) noexcept {
    const NetTick last = newest_;
    newest_ = tick;
    if (!last.IsValid() || tick - last <= 0) {
        floor_ = tick;
        return 0;
    }

    const auto missing = static_cast<uint64>(tick - last - 1);
    if (missing > settings_.maxResimTicks) {
        floor_ = tick;
        ++counts_.snaps;
        return 0;
    }

    counts_.filledTicks += missing;
    return static_cast<uint32>(missing);
}

bool NetPredictionPlan::ShouldCompare(const NetControlReport& report, uint8 version,
                                      NetTick predictedTick) noexcept {
    if (!newest_.IsValid() || !report.tick.IsValid() || report.tick - compared_ <= 0 ||
        report.version != version) {
        return false;
    }

    // 이 상태가 다시 견줄 만해지는 일은 없다. 다음 것을 기다린다.
    if (report.tick < floor_) {
        compared_ = report.tick;
        return false;
    }

    if (!report.isComplete || predictedTick - report.tick > 0) {
        compared_ = report.tick;
        ++counts_.incomplete;
        return false;
    }

    if (skips_ != 0) {
        --skips_;
        compared_ = report.tick;
        ++counts_.skipped;
        return false;
    }

    return true;
}

NetPredictionRepair NetPredictionPlan::RepairFor(NetTick tick) const noexcept {
    if (newest_ - tick <= 0) {
        return NetPredictionRepair::Place;
    }

    return newest_ - tick <= int64{settings_.maxResimTicks} ? NetPredictionRepair::Rerun
                                                            : NetPredictionRepair::Snap;
}

void NetPredictionPlan::NoteMatched(NetTick tick) noexcept {
    compared_ = tick;
    ++counts_.matched;
}

void NetPredictionPlan::NoteRepaired(NetTick tick, NetPredictionRepair repair,
                                     uint32 ranTicks) noexcept {
    compared_ = tick;
    ++counts_.corrections;
    counts_.resimTicks += ranTicks;
    if (repair == NetPredictionRepair::Snap) {
        ++counts_.snaps;
        floor_ = newest_ + 1;
    }
}

void NetPredictionPlan::NoteCost(uint64 elapsedNs) noexcept {
    const uint64 budget = uint64{settings_.budgetMs} * 1'000'000;
    if (budget == 0 || elapsedNs <= budget) {
        return;
    }

    const uint64 over = (elapsedNs - budget + budget - 1) / budget;
    skips_ = static_cast<uint32>(math::Min(over, uint64{MostSkips}));
}

} // namespace rocks::net
