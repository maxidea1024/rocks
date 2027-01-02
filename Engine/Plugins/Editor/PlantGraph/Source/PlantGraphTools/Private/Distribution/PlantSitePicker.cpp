// 자리에 어울리는 항목 고르기(Docs/Design/Foliage 17.14절).
#include "PlantSitePicker.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

uint32 PickIndex(float amount, usize count) noexcept {
    return static_cast<uint32>(
        math::Min(static_cast<usize>(amount * static_cast<float>(count)), count - 1));
}

} // namespace

PlantSitePicker::PlantSitePicker(const PlantConditionSettings& settings, int32 seed,
                                 Allocator& allocator) noexcept
    : settings_(settings), random_(seed), entries_(allocator) {
}

PlantSitePicker::Values PlantSitePicker::ValuesOf(const PlantConditionValues& conditions) noexcept {
    return {{conditions.light, conditions.radius, conditions.upwardness,
             conditions.isTip ? 1.0f : 0.0f, conditions.health, conditions.height,
             conditions.generation}};
}

Result<void> PlantSitePicker::Add(const PlantConditionValues& values) noexcept {
    return entries_.TryPushBack(ValuesOf(values));
}

Result<uint32> PlantSitePicker::Pick(const PlantConditionValues& site, uint64 key, uint32 index,
                                     Scratch& scratch) const noexcept {
    const float amount = random_.Value(key, PlantRandomUse::SitePick, 0, index);
    if (!settings_.HasActive()) {
        return Result<uint32>::Success(PickIndex(amount, entries_.Size()));
    }

    const PlantConditionInfluence* const influences[ConditionCount] = {
        &settings_.light,  &settings_.radius, &settings_.upwardness, &settings_.tip,
        &settings_.health, &settings_.height, &settings_.generation};
    const Values here = ValuesOf(site);
    Array<Scratch::Candidate>& candidates = scratch.candidates;
    candidates.Clear();
    float least = NumericLimits<float>::Max();
    float most = 0.0f;
    for (usize entry = 0; entry < entries_.Size(); ++entry) {
        Scratch::Candidate candidate;
        candidate.entry = static_cast<uint32>(entry);
        candidate.order = random_.Value(key, PlantRandomUse::SiteOrder, candidate.entry, index);
        for (usize at = 0; at < ConditionCount; ++at) {
            const PlantConditionInfluence& influence = *influences[at];
            if (influence.isActive) {
                candidate.score +=
                    influence.weight *
                    math::Abs(entries_[entry].values[at] - (here.values[at] + influence.offset));
            }
        }

        least = math::Min(least, candidate.score);
        most = math::Max(most, candidate.score);
        if (auto added = candidates.TryPushBack(candidate); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    usize close = 0;
    for (Scratch::Candidate& candidate : candidates) {
        candidate.score = most > least ? (candidate.score - least) / (most - least) : 0.0f;
        close += candidate.score < settings_.cutoff ? 1 : 0;
    }

    candidates.Sort([](const Scratch::Candidate& left, const Scratch::Candidate& right) noexcept {
        if (left.score != right.score) {
            return left.score < right.score;
        }

        return left.order != right.order ? left.order < right.order : left.entry < right.entry;
    });
    const usize kept =
        math::Min(math::Max(close, static_cast<usize>(settings_.minCandidates)), candidates.Size());
    return Result<uint32>::Success(uint32{candidates[PickIndex(amount, kept)].entry});
}

} // namespace rocks::plant
