#include "LevelHlodStale.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/String.h>
#include <WorldStreamingEditor/HlodGridPlanner.h>
#include <WorldStreamingEditor/HlodSourceCells.h>

namespace rocks::level_detail {

namespace level_hlod_stale {

constexpr LogCategory LogLevelHlodStale{"LevelAssets"};
// 로그에 이름을 적는 셀 수다.
constexpr uint32 ReportedCellNames = 3;

bool SameGrid(const HlodGridRecord& left, const HlodGridRecord& right) noexcept {
    const StreamingGrid& a = left.grid;
    const StreamingGrid& b = right.grid;
    return a.name == b.name && a.cellSize == b.cellSize && a.loadingRange == b.loadingRange &&
           a.origin == b.origin && a.is2D == b.is2D && a.priority == b.priority &&
           left.sourceGrid == right.sourceGrid &&
           left.sourceLoadingRange == right.sourceLoadingRange && left.stage == right.stage &&
           left.spatiallyLoaded == right.spatiallyLoaded;
}

// 레벨 하나의 비교다.
class HlodStaleCheck {
public:
    HlodStaleCheck(LevelHlodCookState& state, NamePool& names,
                   const WorldStreamingSettings& settings) noexcept
        : state_(state), names_(names), settings_(settings),
          allocator_(*state.embedding->context->allocator), cellNames_(allocator_) {
    }

    Result<void> Run(Span<const Guid> sourceCells, Span<const uint32> dropped) noexcept {
        if (auto compared = CompareCells(sourceCells); !compared) {
            return compared;
        }

        for (const uint32 actor : dropped) {
            if (auto named = NoteDropped(state_.actors[actor]); !named) {
                return named;
            }
        }

        if (auto compared = CompareGrids(); !compared) {
            return compared;
        }

        CookContext& outer = *state_.embedding->context;
        if (newCells_ == 0 && changedCells_ == 0 && dropped.IsEmpty() && !gridsChanged_) {
            return Result<void>::Success();
        }

        Log::Warning(LogLevelHlodStale,
                     "Level {Level} changed after its HLOD was baked: {New} new cells, {Changed} "
                     "cells with moved actors, {Dropped} HLOD actors left out because their cell "
                     "is gone, grid settings {Grids}; cells: {Cells}; bake the HLOD again",
                     outer.entry->id.value, newCells_, changedCells_, dropped.Size(),
                     gridsChanged_ ? StringView("changed") : StringView("unchanged"),
                     cellNames_.IsEmpty() ? StringView("none") : cellNames_.View());
        return ReportStaleHlod(outer, state_.failOnStale, state_.data);
    }

private:
    Result<void> AddCellName(StringView name) noexcept {
        if (namedCells_ == ReportedCellNames) {
            return Result<void>::Success();
        }

        ++namedCells_;
        if (!cellNames_.IsEmpty()) {
            if (auto added = cellNames_.TryAppend(", "); !added) {
                return added;
            }
        }

        return cellNames_.TryAppend(name);
    }

    // 지금의 소스 셀마다 굽기가 본 것과 견준다.
    Result<void> CompareCells(Span<const Guid> sourceCells) noexcept {
        HashMap<Guid, uint32, SeededHash<Guid>> baked(allocator_);
        for (usize index = 0; index < state_.cells.Size(); ++index) {
            if (state_.cells[index].stage != 0) {
                break;
            }

            if (auto inserted = baked.Insert(state_.cells[index].cell, static_cast<uint32>(index));
                !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        const LevelStreamingSplitState& streaming = *state_.embedding->streaming;
        for (usize index = 0; index < sourceCells.Size(); ++index) {
            const StreamingCellPlan& cell = streaming.partition.cells[index];
            if (!IsHlodSourceCell(cell)) {
                continue;
            }

            const uint32* record = baked.Find(sourceCells[index]);
            if (record != nullptr) {
                auto rows = HashHlodSourceRows(allocator_, streaming.descriptors.View(), cell);
                if (!rows) {
                    return Result<void>::Failure(rows.Error());
                }

                if (rows.Value() == state_.cells[*record].rows) {
                    continue;
                }
            }

            ++(record != nullptr ? changedCells_ : newCells_);
            if (auto named = AddCellName(cell.name.View()); !named) {
                return named;
            }
        }

        return Result<void>::Success();
    }

    // 없어진 셀의 이름은 굽기가 적은 것이다.
    Result<void> NoteDropped(const HlodActorRecord& actor) noexcept {
        if (namedCells_ == ReportedCellNames) {
            return Result<void>::Success();
        }

        for (const HlodCellRecord& cell : state_.cells) {
            if (cell.stage == actor.stage && cell.cell == actor.sourceCell) {
                return AddCellName(cell.name.View());
            }
        }

        return Result<void>::Success();
    }

    // 설정으로 격자를 다시 정해 구운 것과 견준다.
    Result<void> CompareGrids() noexcept {
        Array<HlodGridUse> uses(allocator_);
        // uses마다 구운 격자의 번호다.
        Array<uint16> bakedGrids(allocator_);
        for (const HlodActorRecord& actor : state_.actors) {
            if (auto added = AddUse(actor, uses, bakedGrids); !added) {
                return added;
            }

            if (gridsChanged_) {
                return Result<void>::Success();
            }
        }

        HlodGridPlan plan(allocator_);
        if (auto planned = PlanHlodGrids(settings_, names_, uses.View(), plan); !planned) {
            return planned;
        }

        if (plan.problem != HlodGridProblem::None) {
            gridsChanged_ = true;
            return Result<void>::Success();
        }

        for (usize index = 0; index < uses.Size(); ++index) {
            gridsChanged_ = gridsChanged_ || !SameGrid(plan.grids[plan.gridOfUse[index]],
                                                       state_.grids[bakedGrids[index]]);
        }

        return Result<void>::Success();
    }

    Result<void> AddUse(const HlodActorRecord& actor, Array<HlodGridUse>& uses,
                        Array<uint16>& bakedGrids) noexcept {
        // 층과 격자의 짝은 몇 개뿐이라 차례로 찾는다.
        for (usize index = 0; index < uses.Size(); ++index) {
            if (bakedGrids[index] == actor.grid && uses[index].layer == actor.layer.asset) {
                return Result<void>::Success();
            }
        }

        const Name source = state_.grids[actor.grid].sourceGrid;
        for (uint32 grid = 0; grid < settings_.GridCount(); ++grid) {
            auto name = GridName(settings_.Grid(grid).name);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (!(name.Value() == source)) {
                continue;
            }

            if (auto pushed = bakedGrids.TryPushBack(actor.grid); !pushed) {
                return pushed;
            }

            return uses.TryPushBack(HlodGridUse{grid, actor.stage, actor.layer.asset});
        }

        // 소스 격자를 지웠거나 이름을 바꿨다.
        gridsChanged_ = true;
        return Result<void>::Success();
    }

    // 이름을 비운 격자는 주 격자뿐이다.
    Result<Name> GridName(Name name) noexcept {
        return name.IsNone() ? names_.TryIntern(DefaultStreamingGridName)
                             : Result<Name>::Success(name);
    }

    LevelHlodCookState& state_;
    NamePool& names_;
    const WorldStreamingSettings& settings_;
    Allocator& allocator_;
    String cellNames_;
    uint32 namedCells_ = 0;
    usize newCells_ = 0;
    usize changedCells_ = 0;
    bool gridsChanged_ = false;
};

} // namespace level_hlod_stale

Result<void> ReportStaleHlod(CookContext& context, bool fail, AssetId data) noexcept {
    if (fail) {
        Log::Error(level_hlod_stale::LogLevelHlodStale,
                   "Level {Level} cannot be cooked with stale HLOD because failOnStaleHlod is set "
                   "in the cook settings",
                   context.entry->id.value);
        return LevelCookFail(context, AssetDiagnosticCode::HlodOutOfDate,
                             ErrorCode::InvalidArgument, data);
    }

    auto warned =
        PushLevelCookWarning(context, AssetDiagnosticCode::HlodOutOfDate, data, ErrorCode::None);
    return warned ? Result<void>::Success()
                  : LevelCookFail(context, AssetDiagnosticCode::None, warned.Error());
}

Result<void> CheckStaleHlod(LevelHlodCookState& state, NamePool& names,
                            const WorldStreamingSettings& settings, Span<const Guid> sourceCells,
                            Span<const uint32> dropped) noexcept {
    level_hlod_stale::HlodStaleCheck check(state, names, settings);
    return check.Run(sourceCells, dropped);
}

} // namespace rocks::level_detail
