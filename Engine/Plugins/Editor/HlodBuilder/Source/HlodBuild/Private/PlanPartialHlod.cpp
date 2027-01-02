#include <HlodBuild/PlanPartialHlod.h>

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Text/NamePool.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodStandInPlan.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/HlodCellPlanner.h>

namespace rocks {

namespace {

// 앞 결과에서 대신이 들었던 HLOD 셀이다.
struct FormerHlodCell {
    Guid cell;
    // 그 셀에 든 대신의 수다.
    usize members = 0;
};

bool AreSameGrids(const Array<HlodGridRecord>& left, const Array<HlodGridRecord>& right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

// 고른 것이 data에 있는지다. 없어진 대신만 고른 것도 구울 일이다. 그것을 결과에서 빼야 한다.
Result<bool> HasChosen(const HlodJobChoice& choice, const HlodDataValues& data) noexcept {
    HashMap<Guid, uint32> cells(data.cells.GetAllocator());
    for (usize index = 0; index < data.cells.Size(); ++index) {
        if (auto added = cells.Insert(data.cells[index].cell, static_cast<uint32>(index)); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    for (const HlodActorRecord& actor : data.actors) {
        const uint32* cell = cells.Find(actor.sourceCell);
        if (cell != nullptr &&
            choice.Includes(actor.stage, data.cells[*cell].name.View(), actor.layer.asset)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

class PartialHlodPlanner {
public:
    PartialHlodPlanner(const HlodStandInPlan& plan, const HlodPartialChoice& partial,
                       HlodPartialPlan& out) noexcept
        : plan_(plan), partial_(partial), out_(out), published_(out.scopes.GetAllocator()),
          former_(out.scopes.GetAllocator()), cells_(out.scopes.GetAllocator()) {
    }

    Result<void> Plan(const WorldStreamingSettings& settings, NamePool& names,
                      const LevelStreamingOwners& owners) noexcept {
        auto problem = FindProblem();
        if (!problem) {
            return Result<void>::Failure(problem.Error());
        }

        out_.problem = problem.Value();
        if (out_.problem != HlodPartialProblem::None) {
            return Result<void>::Success();
        }

        auto read = ReadFormerCells(settings, names, owners);
        if (!read || out_.problem != HlodPartialProblem::None) {
            return read;
        }

        for (const HlodCellRecord& cell : plan_.data.cells) {
            if (auto added = cells_.Insert(cell.cell, &cell); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (usize index = 0; index < plan_.standIns.Size(); ++index) {
            const HlodStandInScope scope = ScopeOf(index);
            // 단계 0의 소스는 보통 셀이라 기댈 앞 단계가 없다.
            if (scope == HlodStandInScope::Checked && plan_.data.actors[index].stage == 0) {
                out_.problem = HlodPartialProblem::CellsChanged;
                return Result<void>::Success();
            }

            if (auto added = out_.scopes.TryPushBack(scope); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<HlodPartialProblem> FindProblem() const noexcept {
        using Out = Result<HlodPartialProblem>;
        if (partial_.previous.actors.IsEmpty()) {
            return Out::Success(HlodPartialProblem::NoResult);
        }

        auto chosen = HasChosen(partial_.choice, plan_.data);
        if (chosen && !chosen.Value()) {
            chosen = HasChosen(partial_.choice, partial_.previous);
        }

        if (!chosen) {
            return Out::Failure(chosen.Error());
        }

        if (!chosen.Value()) {
            return Out::Success(HlodPartialProblem::NothingChosen);
        }

        return Out::Success(AreSameGrids(plan_.data.grids, partial_.previous.grids)
                                ? HlodPartialProblem::None
                                : HlodPartialProblem::GridsChanged);
    }

    // 앞 결과를 그때의 상자로 나눈다.
    Result<void> ReadFormerCells(const WorldStreamingSettings& settings, NamePool& names,
                                 const LevelStreamingOwners& owners) noexcept {
        Allocator& allocator = out_.scopes.GetAllocator();
        Array<Guid> cellIds(allocator);
        for (const LevelStreamingCell& cell : owners.cells) {
            if (auto added = cellIds.TryPushBack(cell.id); !added) {
                return added;
            }
        }

        const Array<HlodActorRecord>& actors = partial_.previous.actors;
        HlodCellPlanSet cells(allocator);
        const HlodCellPlanInput input{settings,
                                      names,
                                      owners.layerTypes.View(),
                                      cellIds.View(),
                                      partial_.previous.grids.View(),
                                      actors.View()};
        if (auto planned = PlanHlodCells(input, cells); !planned) {
            if (planned.Error() != ErrorCode::InvalidArgument &&
                planned.Error() != ErrorCode::CorruptData) {
                return planned;
            }

            out_.problem = HlodPartialProblem::CellsChanged;
            return Result<void>::Success();
        }

        for (const HlodActorRecord& actor : actors) {
            if (auto added = published_.Add(actor.entity); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (const HlodCellPlan& cell : cells.cells) {
            for (const uint32 row : cell.cell.rows) {
                if (auto added = former_.Insert(actors[row].entity,
                                                FormerHlodCell{cell.id, cell.cell.rows.Size()});
                    !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        return Result<void>::Success();
    }

    HlodStandInScope ScopeOf(usize index) const noexcept {
        const HlodActorRecord& record = plan_.data.actors[index];
        const HlodCellRecord* const* cell = cells_.Find(record.sourceCell);
        if (cell != nullptr &&
            partial_.choice.Includes(record.stage, (*cell)->name.View(), record.layer.asset)) {
            return HlodStandInScope::Chosen;
        }

        return published_.Contains(record.entity) && HasSameSources(index)
                   ? HlodStandInScope::Kept
                   : HlodStandInScope::Checked;
    }

    // 앞 결과는 층의 부모를 적지 않는다. 그래서 그 셀에 들었던 대신이 모두 소스일 때만 그대로라고
    // 본다. 아닐 때 key를 보는 것은 시간만 더 든다.
    bool HasSameSources(usize index) const noexcept {
        const HlodActorRecord& record = plan_.data.actors[index];
        const Array<uint32>& sources = plan_.standIns[index].sources;
        for (const uint32 source : sources) {
            const FormerHlodCell* before = former_.Find(plan_.data.actors[source].entity);
            if (before == nullptr || before->cell != record.sourceCell ||
                before->members != sources.Size()) {
                return false;
            }
        }

        return true;
    }

    const HlodStandInPlan& plan_;
    const HlodPartialChoice& partial_;
    HlodPartialPlan& out_;
    // 앞 결과에 있는 대신의 entity다.
    HashSet<Guid> published_;
    HashMap<Guid, FormerHlodCell> former_;
    HashMap<Guid, const HlodCellRecord*> cells_;
};

} // namespace

Result<void> PlanPartialHlod(const WorldStreamingSettings& settings, NamePool& names,
                             const LevelStreamingOwners& owners, const HlodStandInPlan& plan,
                             const HlodPartialChoice& partial, HlodPartialPlan& out) noexcept {
    out = HlodPartialPlan(out.scopes.GetAllocator());
    PartialHlodPlanner planner(plan, partial, out);
    return planner.Plan(settings, names, owners);
}

} // namespace rocks
