#include "HlodTransition.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::detail {

HlodTransition::HlodTransition(Allocator& allocator, IHlodTransitionHost& host) noexcept
    : allocator_(&allocator), host_(host), standIns_(allocator), cells_(allocator),
      replacements_(allocator), arrivals_(allocator), holds_(allocator), prepared_(allocator) {
}

void HlodTransition::Clear() noexcept {
    standIns_.Clear();
    cells_.Clear();
    replacements_.Clear();
    arrivals_.Clear();
    holds_.Clear();
    prepared_.Clear();
}

Result<void> HlodTransition::Start(Span<const StreamingCellInfo> cells) noexcept {
    Clear();
    const auto build = [&]() noexcept -> Result<void> {
        if (auto sized = cells_.TryResize(cells.Size()); !sized) {
            return sized;
        }

        for (uint32 number = 0; number < cells.Size(); ++number) {
            Cell& cell = cells_[number];
            cell.firstStandIn = static_cast<uint32>(standIns_.Size());
            cell.standInCount = static_cast<uint32>(cells[number].hlodSources.Size());
            cell.uncoveredSources = cell.standInCount;
            for (const HlodCellSource& source : cells[number].hlodSources) {
                if (source.sourceCell >= number) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }

                StandIn standIn;
                standIn.actor = source.actor;
                standIn.cell = number;
                standIn.source = source.sourceCell;
                if (auto added = standIns_.TryPushBack(standIn); !added) {
                    return added;
                }

                ++cells_[source.sourceCell].replacementCount;
            }
        }

        if (auto sized = replacements_.TryResize(standIns_.Size()); !sized) {
            return sized;
        }

        uint32 first = 0;
        for (Cell& cell : cells_) {
            cell.firstReplacement = first;
            first += cell.replacementCount;
            // 아래에서 채우며 다시 센다.
            cell.replacementCount = 0;
        }

        for (uint32 number = 0; number < standIns_.Size(); ++number) {
            Cell& source = cells_[standIns_[number].source];
            replacements_[source.firstReplacement + source.replacementCount] = number;
            ++source.replacementCount;
        }

        if (auto reserved = arrivals_.TryReserve(cells.Size()); !reserved) {
            return reserved;
        }

        if (auto reserved = holds_.TryReserve(cells.Size()); !reserved) {
            return reserved;
        }

        return prepared_.TryReserve(standIns_.Size());
    };
    auto built = build();
    if (!built) {
        Clear();
    }

    return built;
}

void HlodTransition::SetSettings(const HlodTransitionSettings& settings, uint64 now) noexcept {
    const bool changed = settings_.enabled != settings.enabled;
    const bool recovers = settings_.ignoresSources != settings.ignoresSources;
    settings_ = settings;
    for (uint32 standIn = 0; changed && standIn < standIns_.Size(); ++standIn) {
        UpdateStandIn(standIn, now);
    }

    // 대신은 늘 소스보다 뒤 셀에 있어 앞에서부터 고치면 된다.
    for (uint32 cell = 0; recovers && cell < cells_.Size(); ++cell) {
        UpdateCovered(cell, now);
    }
}

uint32 HlodTransition::FindStandIn(uint32 cell, const Guid& actor) const noexcept {
    if (cell >= cells_.Size()) {
        return NoStandIn;
    }

    uint32 first = cells_[cell].firstStandIn;
    uint32 count = cells_[cell].standInCount;
    const uint32 end = first + count;
    while (count > 0) {
        const uint32 half = count / 2;
        if (GuidLess(standIns_[first + half].actor, actor)) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    return first < end && standIns_[first].actor == actor ? first : NoStandIn;
}

HlodStandInState HlodTransition::State(uint32 standIn) const noexcept {
    return standIn < standIns_.Size() ? standIns_[standIn].state : HlodStandInState::Hidden;
}

bool HlodTransition::HasStandIns(uint32 cell) const noexcept {
    return cell < cells_.Size() && cells_[cell].replacementCount != 0;
}

bool HlodTransition::IsCovered(uint32 cell) const noexcept {
    return cell < cells_.Size() && cells_[cell].covered;
}

bool HlodTransition::CoversAfterRemoval(const Cell& cell) const noexcept {
    return cell.standInCount != 0 && cell.uncoveredSources == 0;
}

void HlodTransition::SetState(uint32 standIn, HlodStandInState state) noexcept {
    if (standIns_[standIn].state != state) {
        standIns_[standIn].state = state;
        host_.ApplyStandIn(standIn, state);
    }
}

void HlodTransition::UpdateStandIn(uint32 standIn, uint64 now) noexcept {
    StandIn& value = standIns_[standIn];
    if (!value.attached) {
        return;
    }

    if (settings_.enabled && !cells_[value.source].covered) {
        if (value.state != HlodStandInState::Shown) {
            value.shownAt = now;
            SetState(standIn, HlodStandInState::Shown);
        }
    } else if (value.state == HlodStandInState::Shown || !settings_.enabled) {
        // 준비하는 것은 기다리는 셀이 없어지면 Advance가 그만둔다.
        SetState(standIn, HlodStandInState::Hidden);
    }
}

void HlodTransition::UpdateCovered(uint32 cell, uint64 now) noexcept {
    Cell& value = cells_[cell];
    const bool counts = !settings_.ignoresSources || value.standInCount != 0;
    const bool covered = (value.settled && counts) || CoversAfterRemoval(value);
    if (covered == value.covered) {
        return;
    }

    value.covered = covered;
    for (uint32 index = 0; index < value.replacementCount; ++index) {
        const uint32 standIn = replacements_[value.firstReplacement + index];
        UpdateStandIn(standIn, now);
        // 대신은 늘 소스보다 뒤 셀에 있어 되풀이가 끝난다.
        Cell& owner = cells_[standIns_[standIn].cell];
        owner.uncoveredSources = covered ? owner.uncoveredSources - 1 : owner.uncoveredSources + 1;
        UpdateCovered(standIns_[standIn].cell, now);
    }
}

void HlodTransition::AttachStandIn(uint32 standIn, uint64 now) noexcept {
    if (standIn >= standIns_.Size() || standIns_[standIn].attached) {
        return;
    }

    standIns_[standIn].attached = true;
    standIns_[standIn].state = HlodStandInState::Hidden;
    UpdateStandIn(standIn, now);
}

void HlodTransition::DetachStandIn(uint32 standIn) noexcept {
    if (standIn < standIns_.Size()) {
        // prepared_에 남은 번호는 뒤의 Advance가 뺀다.
        standIns_[standIn].attached = false;
        standIns_[standIn].state = HlodStandInState::Hidden;
    }
}

void HlodTransition::FinishAdoption(uint32 cell, Array<ObjectHandle>&& components,
                                    uint64 now) noexcept {
    if (cell >= cells_.Size() || cells_[cell].adopted) {
        return;
    }

    cells_[cell].adopted = true;
    if (components.IsEmpty() || !settings_.waits) {
        Settle(cell, now);
        return;
    }

    Arrival arrival(*allocator_);
    arrival.cell = cell;
    arrival.startedAt = now;
    arrival.components = Move(components);
    // Start가 셀 수만큼 자리를 확보했다.
    (void)arrivals_.TryPushBack(Move(arrival));
}

void HlodTransition::Settle(uint32 cell, uint64 now) noexcept {
    cells_[cell].settled = true;
    UpdateCovered(cell, now);
}

void HlodTransition::RemoveCell(uint32 cell, uint64 now) noexcept {
    if (cell >= cells_.Size() || !cells_[cell].adopted) {
        return;
    }

    for (usize index = 0; index < arrivals_.Size(); ++index) {
        if (arrivals_[index].cell == cell) {
            (void)arrivals_.TryRemoveAt(index);
            break;
        }
    }

    Cell& value = cells_[cell];
    for (uint32 index = 0; index < value.standInCount; ++index) {
        DetachStandIn(value.firstStandIn + index);
    }

    value.adopted = false;
    value.settled = false;
    UpdateCovered(cell, now);
}

bool HlodTransition::CanTakeOver(uint32 standIn) noexcept {
    StandIn& value = standIns_[standIn];
    if (!host_.IsCellAllowed(value.cell)) {
        // 소스도 같은 층이라 함께 사라지는 것이 맞다.
        return true;
    }

    if (!host_.IsCellWanted(value.cell) || host_.HasCellFailed(value.cell)) {
        // 그 자리는 더 먼 단계가 덮는다.
        return CanHandOver(value.cell);
    }

    if (!cells_[value.cell].adopted) {
        return false;
    }

    if (!value.attached) {
        // 게임이 Actor를 없앴다. 기다려도 오지 않는다.
        return true;
    }

    // 준비가 끝난 것도 적는다. 빼면 Advance가 숨겨 놓은 자원을 놓고 처음부터 다시 준비한다.
    value.asked = true;
    if (!value.listed) {
        value.listed = true;
        // Start가 대신 수만큼 자리를 확보했다.
        (void)prepared_.TryPushBack(standIn);
    }

    if (value.state == HlodStandInState::Hidden) {
        SetState(standIn, HlodStandInState::Preparing);
    }

    return host_.IsStandInReady(standIn);
}

bool HlodTransition::CanHandOver(uint32 cell) noexcept {
    const Cell& value = cells_[cell];
    bool ready = true;
    for (uint32 index = 0; index < value.replacementCount; ++index) {
        ready = CanTakeOver(replacements_[value.firstReplacement + index]) && ready;
    }

    return ready;
}

bool HlodTransition::ShouldHold(uint32 cell) noexcept {
    if (!HasStandIns(cell) || !settings_.enabled || !settings_.waits ||
        CoversAfterRemoval(cells_[cell])) {
        return false;
    }

    if (CanHandOver(cell)) {
        return false;
    }

    Cell& value = cells_[cell];
    value.asked = true;
    if (!value.held) {
        value.held = true;
        // Start가 셀 수만큼 자리를 확보했다.
        (void)holds_.TryPushBack(Hold{cell});
        return settings_.maxWaitNanoseconds != 0;
    }

    for (const Hold& hold : holds_) {
        if (hold.cell == cell && hold.waited >= settings_.maxWaitNanoseconds) {
            ++stats_.holdTimeouts;
            return false;
        }
    }

    return true;
}

void HlodTransition::AdvanceArrivals(uint64 now) noexcept {
    uint32 queries = 0;
    for (usize index = 0; index < arrivals_.Size();) {
        Arrival& arrival = arrivals_[index];
        bool done = !settings_.waits;
        while (!done && queries < settings_.maxQueries) {
            ++queries;
            if (!host_.IsComponentReady(arrival.components[arrival.next])) {
                break;
            }

            ++arrival.next;
            done = arrival.next == arrival.components.Size();
        }

        const uint64 waited = now - arrival.startedAt;
        if (done) {
            stats_.longestArrivalNanoseconds = math::Max(stats_.longestArrivalNanoseconds, waited);
        } else if (waited >= settings_.maxWaitNanoseconds) {
            ++stats_.arrivalTimeouts;
            done = true;
        }

        if (!done) {
            ++index;
            continue;
        }

        const uint32 cell = arrival.cell;
        (void)arrivals_.TryRemoveAt(index);
        Settle(cell, now);
    }
}

void HlodTransition::AdvanceHolds(uint64 elapsed) noexcept {
    for (usize index = 0; index < holds_.Size();) {
        Hold& hold = holds_[index];
        Cell& cell = cells_[hold.cell];
        if (!cell.asked) {
            // 내려갔거나 다시 바라게 됐다. 다음에 기다릴 때는 처음부터 잰다.
            cell.held = false;
            (void)holds_.TryRemoveAtSwap(index);
            continue;
        }

        hold.waited += hold.fresh ? 0 : elapsed;
        hold.fresh = false;
        cell.asked = false;
        ++index;
    }

    for (usize index = 0; index < prepared_.Size();) {
        const uint32 standIn = prepared_[index];
        StandIn& value = standIns_[standIn];
        if (value.asked) {
            value.asked = false;
            ++index;
            continue;
        }

        if (value.state == HlodStandInState::Preparing) {
            SetState(standIn, HlodStandInState::Hidden);
        }

        value.listed = false;
        (void)prepared_.TryRemoveAtSwap(index);
    }
}

void HlodTransition::Advance(uint64 now, bool paused) noexcept {
    const uint64 elapsed = now - advancedAt_;
    advancedAt_ = now;
    AdvanceArrivals(now);
    // 일시정지한 프레임에는 아무 셀도 묻지 않는다. 그것을 그만둔 것으로 보지 않는다.
    if (!paused) {
        AdvanceHolds(elapsed);
    }
}

bool HlodTransition::IsSettled(uint64 now) const noexcept {
    for (uint32 standIn = 0; settings_.waits && standIn < standIns_.Size(); ++standIn) {
        const StandIn& value = standIns_[standIn];
        if (value.attached && value.state == HlodStandInState::Shown &&
            now - value.shownAt < settings_.maxWaitNanoseconds && !host_.IsStandInReady(standIn)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::detail
