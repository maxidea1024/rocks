#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <World/Streaming/HlodGridSettings.h>
#include <World/Streaming/HlodStages.h>
#include <WorldStreamingEditor/HlodGridPlanner.h>

namespace rocks {

namespace hlod_grid_planner {

// 자동 격자가 두 배로 늘리는 값이다.
struct GridReach {
    int64 cellSize = 0;
    int64 loadingRange = 0;
};

// PlanHlodGrids 한 번의 계산이다.
class HlodGridPlanner {
public:
    HlodGridPlanner(const WorldStreamingSettings& settings, NamePool& names,
                    Span<const HlodGridUse> uses, HlodGridPlan& out) noexcept
        : settings_(settings), names_(names), uses_(uses), out_(out),
          allocator_(out.grids.GetAllocator()), sourceNames_(allocator_), reach_(allocator_),
          gridNames_(allocator_) {
    }

    Result<void> Plan() noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return prepared;
        }

        for (uint32 stage = 0; stage < MaxHlodStages; ++stage) {
            const usize first = out_.grids.Size();
            for (usize index = 0; index < uses_.Size(); ++index) {
                if (uses_[index].stage != stage) {
                    continue;
                }

                if (auto placed = Place(index); !placed) {
                    return placed;
                }

                if (out_.problem != HlodGridProblem::None) {
                    out_.problemUse = static_cast<uint32>(index);
                    out_.grids.Clear();
                    out_.gridOfUse.Clear();
                    return Result<void>::Success();
                }
            }

            WidenReach(first);
        }

        return SortGrids();
    }

private:
    Result<void> Prepare() noexcept {
        for (const HlodGridUse& use : uses_) {
            if (use.sourceGrid >= settings_.GridCount() || use.stage >= MaxHlodStages) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = out_.gridOfUse.TryPushBack(static_cast<uint16>(0)); !pushed) {
                return pushed;
            }
        }

        for (uint32 index = 0; index < settings_.GridCount(); ++index) {
            const StreamingGrid& grid = settings_.Grid(index);
            auto name = ResolveName(grid.name);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            if (auto pushed = sourceNames_.TryPushBack(name.Value()); !pushed) {
                return pushed;
            }

            if (auto pushed = reach_.TryPushBack(GridReach{grid.cellSize, grid.loadingRange});
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 비운 이름은 주 격자다.
    Result<Name> ResolveName(Name name) noexcept {
        if (!name.IsNone()) {
            return Result<Name>::Success(name);
        }

        if (!settings_.mainGrid.name.IsNone()) {
            return Result<Name>::Success(settings_.mainGrid.name);
        }

        return names_.TryIntern(DefaultStreamingGridName);
    }

    // uses의 소스 격자와 층을 담는 사용자 격자다. 없으면 null이다.
    Result<const HlodGridSettings*> FindSettings(const HlodGridUse& use) noexcept {
        using Out = Result<const HlodGridSettings*>;
        for (const HlodGridSettings& grid : settings_.hlodGrids) {
            auto source = ResolveName(grid.sourceGrid);
            if (!source) {
                return Out::Failure(source.Error());
            }

            if (!(source.Value() == sourceNames_[use.sourceGrid])) {
                continue;
            }

            for (const SoftObjectRef<Object>& layer : grid.layers) {
                if (layer.asset == use.layer) {
                    return Out::Success(&grid);
                }
            }
        }

        return Out::Success(nullptr);
    }

    // "<소스 격자>:<격자>"다.
    Result<String> GridText(Name source, StringView grid) noexcept {
        auto lease = names_.Acquire(source);
        if (!lease) {
            return Result<String>::Failure(lease.Error());
        }

        return TryFormat(allocator_, "{}{}{}", lease.Value().View(), HlodGridNameSeparator, grid);
    }

    Result<String> GridText(const HlodGridUse& use, const HlodGridSettings* chosen) noexcept {
        const Name source = sourceNames_[use.sourceGrid];
        if (chosen == nullptr) {
            auto automatic = TryFormat(allocator_, "Hlod{}", use.stage);
            return automatic ? GridText(source, automatic.Value().View()) : Move(automatic);
        }

        auto lease = names_.Acquire(chosen->name);
        return lease ? GridText(source, lease.Value().View())
                     : Result<String>::Failure(lease.Error());
    }

    Result<void> Place(usize index) noexcept {
        const HlodGridUse& use = uses_[index];
        auto chosen = FindSettings(use);
        if (!chosen) {
            return Result<void>::Failure(chosen.Error());
        }

        auto text = GridText(use, chosen.Value());
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        auto name = names_.TryIntern(text.Value().View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        for (usize grid = 0; grid < out_.grids.Size(); ++grid) {
            if (!(out_.grids[grid].grid.name == name.Value())) {
                continue;
            }

            if (out_.grids[grid].stage != use.stage) {
                out_.problem = HlodGridProblem::TwoStages;
            }

            out_.gridOfUse[index] = static_cast<uint16>(grid);
            return Result<void>::Success();
        }

        if (out_.grids.Size() > NumericLimits<uint16>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        HlodGridRecord record;
        if (!Describe(use, chosen.Value(), record)) {
            out_.problem = HlodGridProblem::TooLarge;
            return Result<void>::Success();
        }

        record.grid.name = name.Value();
        out_.gridOfUse[index] = static_cast<uint16>(out_.grids.Size());
        text.Value().ToLowerAscii();
        if (auto pushed = gridNames_.TryPushBack(Move(text.Value())); !pushed) {
            return pushed;
        }

        return out_.grids.TryPushBack(record);
    }

    // 이름을 뺀 칸을 채운다. 값이 int32에 들지 않으면 거짓이다.
    bool Describe(const HlodGridUse& use, const HlodGridSettings* chosen,
                  HlodGridRecord& out) const noexcept {
        const StreamingGrid& source = settings_.Grid(use.sourceGrid);
        out.sourceGrid = sourceNames_[use.sourceGrid];
        out.sourceLoadingRange = source.loadingRange;
        out.stage = use.stage;
        out.grid.origin = source.origin;
        out.grid.is2D = source.is2D;
        out.grid.clientOnlyVisible = true;
        if (chosen != nullptr) {
            out.grid.cellSize = chosen->cellSize;
            out.grid.loadingRange = chosen->loadingRange;
            out.grid.priority = chosen->priority;
            out.spatiallyLoaded = chosen->spatiallyLoaded;
            return true;
        }

        const GridReach& before = reach_[use.sourceGrid];
        if (before.cellSize * 2 > NumericLimits<int32>::Max() ||
            before.loadingRange * 2 > NumericLimits<int32>::Max()) {
            return false;
        }

        out.grid.cellSize = static_cast<int32>(before.cellSize * 2);
        out.grid.loadingRange = static_cast<int32>(before.loadingRange * 2);
        return true;
    }

    // first부터의 격자(방금 정한 단계)로 다음 단계의 자동 격자가 볼 값을 바꾼다. 늘 올라와 있는
    // 격자는 범위가 없으므로 세지 않는다.
    void WidenReach(usize first) noexcept {
        for (usize source = 0; source < reach_.Size(); ++source) {
            GridReach widest;
            for (usize index = first; index < out_.grids.Size(); ++index) {
                const HlodGridRecord& record = out_.grids[index];
                if (!record.spatiallyLoaded || !(record.sourceGrid == sourceNames_[source])) {
                    continue;
                }

                widest.cellSize = math::Max(widest.cellSize, int64{record.grid.cellSize});
                widest.loadingRange =
                    math::Max(widest.loadingRange, int64{record.grid.loadingRange});
            }

            if (widest.cellSize > 0) {
                reach_[source] = widest;
            }
        }
    }

    // 격자를 만든 차례는 uses의 차례를 따르므로 이름 순으로 바꾼다.
    Result<void> SortGrids() noexcept {
        Array<uint16> order(allocator_);
        Array<uint16> placeOf(allocator_);
        for (usize index = 0; index < out_.grids.Size(); ++index) {
            if (!order.TryPushBack(static_cast<uint16>(index)) ||
                !placeOf.TryPushBack(static_cast<uint16>(0))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        algo::Sort(order.View(), [&](uint16 left, uint16 right) noexcept {
            const uint8 leftStage = out_.grids[left].stage;
            const uint8 rightStage = out_.grids[right].stage;
            return leftStage != rightStage ? leftStage < rightStage
                                           : StringView::CompareBytes(gridNames_[left].View(),
                                                                      gridNames_[right].View()) < 0;
        });
        Array<HlodGridRecord> sorted(allocator_);
        for (usize place = 0; place < order.Size(); ++place) {
            placeOf[order[place]] = static_cast<uint16>(place);
            if (auto pushed = sorted.TryPushBack(out_.grids[order[place]]); !pushed) {
                return pushed;
            }
        }

        out_.grids = Move(sorted);
        for (uint16& grid : out_.gridOfUse) {
            grid = placeOf[grid];
        }

        return Result<void>::Success();
    }

    const WorldStreamingSettings& settings_;
    NamePool& names_;
    Span<const HlodGridUse> uses_;
    HlodGridPlan& out_;
    Allocator& allocator_;
    // settings의 격자마다의 정해진 이름과, 앞 단계까지의 가장 큰 값이다.
    Array<Name> sourceNames_;
    Array<GridReach> reach_;
    // out_.grids와 같은 차례의 소문자 이름이다.
    Array<String> gridNames_;
};

} // namespace hlod_grid_planner

Result<void> PlanHlodGrids(const WorldStreamingSettings& settings, NamePool& names,
                           Span<const HlodGridUse> uses, HlodGridPlan& out) noexcept {
    out.grids.Clear();
    out.gridOfUse.Clear();
    out.problem = HlodGridProblem::None;
    out.problemUse = 0;
    auto planned = hlod_grid_planner::HlodGridPlanner(settings, names, uses, out).Plan();
    if (!planned) {
        out.grids.Clear();
        out.gridOfUse.Clear();
    }

    return planned;
}

} // namespace rocks
