#include <HlodBuild/PlanHlodStandIns.h>

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Text/NamePool.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodPartialChoice.h>
#include <LevelAssets/LevelHlodData.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <World/Streaming/HlodStages.h>
#include <World/Streaming/WorldStreamingSettings.h>
#include <WorldStreamingEditor/HlodCellPlanner.h>

namespace rocks {

namespace {

// 한 단계의 대신 하나다. 격자가 정해지기 전의 값이다.
struct StageStandIn {
    explicit StageStandIn(Allocator& allocator) noexcept
        : planned(allocator), worldLayers(allocator) {
    }

    HlodPlannedStandIn planned;
    Guid sourceCell;
    AssetId layer;
    uint32 sourceGrid = 0;
    Box<double> bounds = Box<double>::Empty();
    // WorldStreamingSettings::layers 번호다.
    Array<uint16> worldLayers;
};

class StandInPlanner {
public:
    StandInPlanner(const WorldStreamingSettings& settings, NamePool& names,
                   const LevelStreamingOwners& owners, const HlodCollectedSources& collected,
                   Span<const HlodLayerParent> layers, HlodStandInPlan& out,
                   const HlodPartialChoice* partial) noexcept
        : settings_(settings), names_(names), owners_(owners), collected_(collected),
          layers_(layers), out_(out), partial_(partial), allocator_(out.standIns.GetAllocator()),
          cellIds_(allocator_), uses_(allocator_), sourceGrids_(allocator_), stage_(allocator_),
          cells_(allocator_), previous_(allocator_) {
    }

    Result<void> Plan() noexcept {
        if (auto read = ReadPrevious(); !read) {
            return read;
        }

        if (auto started = StartFromCells(); !started) {
            return started;
        }

        for (uint32 stage = 0; !stage_.IsEmpty(); ++stage) {
            if (stage == MaxHlodStages) {
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

            if (auto added = AddStage(static_cast<uint8>(stage)); !added) {
                return added;
            }

            if (out_.problem != HlodGridProblem::None) {
                return Result<void>::Success();
            }

            if (auto next = StartFromStandIns(static_cast<uint8>(stage)); !next) {
                return next;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> ReadPrevious() noexcept {
        if (partial_ == nullptr) {
            return Result<void>::Success();
        }

        for (const HlodActorRecord& record : partial_->previous.actors) {
            if (auto added = previous_.Insert(record.entity, &record); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    // 잇는 대신이면 앞 결과의 기록이다. 굽거나 앞 결과가 없으면 null이다.
    const HlodActorRecord* FindKept(const LevelStreamingCell& cell, AssetId layer) const noexcept {
        if (partial_ == nullptr || partial_->choice.Includes(0, cell.name.View(), layer)) {
            return nullptr;
        }

        const HlodActorRecord* const* record = previous_.Find(HlodActorEntityId(layer, cell.id));
        return record != nullptr ? *record : nullptr;
    }

    // 단계 0의 소스는 보통 셀이다. 대신을 만들지 않는 셀도 적는다.
    Result<void> StartFromCells() noexcept {
        for (const LevelStreamingCell& cell : owners_.cells) {
            if (auto added = cellIds_.TryPushBack(cell.id); !added) {
                return added;
            }

            if (!cell.spatial || cell.rowCount == 0) {
                continue;
            }

            if (auto added = AddCell(cell.id, 0, cell.name.View(), cell.rows); !added) {
                return added;
            }
        }

        SortCells(0);
        for (usize index = 0; index < collected_.cells.Size(); ++index) {
            const HlodCellSources& sources = collected_.cells[index];
            const LevelStreamingCell& cell = owners_.cells[sources.cell];
            if (!cell.spatial || sources.sources.IsEmpty()) {
                continue;
            }

            StageStandIn standIn(allocator_);
            standIn.planned.collected = static_cast<uint32>(index);
            standIn.planned.visibleDistance = settings_.Grid(cell.grid).loadingRange;
            standIn.sourceCell = cell.id;
            standIn.layer = sources.layer;
            standIn.sourceGrid = cell.grid;
            for (const HlodSource& source : sources.sources) {
                standIn.bounds = standIn.bounds.Union(source.bounds);
            }

            if (const HlodActorRecord* kept = FindKept(cell, sources.layer)) {
                standIn.bounds = Box<double>(kept->boundsMin, kept->boundsMax);
            }

            if (auto added = AddStandIn(Move(standIn), cell.layers.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 이 단계의 격자를 정하고 대신을 표에 넣은 뒤 셀로 나눈다.
    Result<void> AddStage(uint8 stage) noexcept {
        stage_.Sort([](const StageStandIn& left, const StageStandIn& right) noexcept {
            return left.sourceCell != right.sourceCell
                       ? GuidLess(left.sourceCell, right.sourceCell)
                       : GuidLess(left.layer.value, right.layer.value);
        });
        for (const StageStandIn& standIn : stage_) {
            if (FindUse(stage, standIn) == uses_.Size()) {
                if (auto added = uses_.TryPushBack({standIn.sourceGrid, stage, standIn.layer});
                    !added) {
                    return added;
                }
            }
        }

        HlodGridPlan grids(allocator_);
        if (auto planned = PlanHlodGrids(settings_, names_, uses_.View(), grids); !planned) {
            return planned;
        }

        if (grids.problem != HlodGridProblem::None) {
            out_.problem = grids.problem;
            out_.problemLayer = uses_[grids.problemUse].layer;
            return Result<void>::Success();
        }

        // 앞 단계의 답은 그대로이고 뒤에 이 단계의 격자가 붙는다.
        if (auto sized = sourceGrids_.TryResize(grids.grids.Size()); !sized) {
            return sized;
        }

        for (usize use = 0; use < uses_.Size(); ++use) {
            sourceGrids_[grids.gridOfUse[use]] = uses_[use].sourceGrid;
        }

        out_.data.grids = Move(grids.grids);
        for (StageStandIn& standIn : stage_) {
            const uint16 grid = grids.gridOfUse[FindUse(stage, standIn)];
            if (auto added = AddActor(stage, grid, standIn); !added) {
                return added;
            }
        }

        const HlodCellPlanInput input{settings_,
                                      names_,
                                      owners_.layerTypes.View(),
                                      cellIds_.View(),
                                      out_.data.grids.View(),
                                      out_.data.actors.View()};
        return PlanHlodCells(input, cells_);
    }

    // 다음 단계의 소스는 이 단계의 대신을 나눈 셀이다. 셀마다 부모 층이 같은 것끼리 모은다.
    Result<void> StartFromStandIns(uint8 stage) noexcept {
        stage_.Clear();
        const usize firstCell = out_.data.cells.Size();
        for (const HlodCellPlan& plan : cells_.cells) {
            if (plan.stage != stage) {
                continue;
            }

            if (auto started = StartFromCell(plan); !started) {
                return started;
            }
        }

        if (stage_.IsEmpty()) {
            return Result<void>::Success();
        }

        for (const HlodCellPlan& plan : cells_.cells) {
            if (plan.stage == stage && plan.cell.spatial && stage + 1u < MaxHlodStages) {
                if (auto added = AddCell(plan.id, static_cast<uint8>(stage + 1),
                                         plan.cell.name.View(), ContentHash{});
                    !added) {
                    return added;
                }
            }
        }

        SortCells(firstCell);
        return Result<void>::Success();
    }

    Result<void> StartFromCell(const HlodCellPlan& plan) noexcept {
        const usize first = stage_.Size();
        for (const uint32 actor : plan.cell.rows) {
            const HlodActorRecord& record = out_.data.actors[actor];
            const HlodLayerParent* layer = FindLayer(record.layer.asset);
            if (layer == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (layer->parent.IsNull()) {
                continue;
            }

            // 늘 올라와 있는 대신은 멀어져도 사라지지 않으므로 그것의 대신이 필요 없다.
            if (!plan.cell.spatial) {
                if (auto noted = NoteUnusedParent(layer->layer); !noted) {
                    return noted;
                }

                continue;
            }

            usize at = first;
            while (at < stage_.Size() && !(stage_[at].layer == layer->parent)) {
                ++at;
            }

            if (at == stage_.Size()) {
                StageStandIn standIn(allocator_);
                standIn.planned.visibleDistance = out_.data.grids[plan.cell.grid].grid.loadingRange;
                standIn.sourceCell = plan.id;
                standIn.layer = layer->parent;
                standIn.sourceGrid = sourceGrids_[plan.cell.grid];
                if (auto added = AddStandIn(Move(standIn), plan.cell.layers.View()); !added) {
                    return added;
                }
            }

            StageStandIn& standIn = stage_[at];
            standIn.bounds = standIn.bounds.Union(Box<double>(record.boundsMin, record.boundsMax));
            if (auto added = standIn.planned.sources.TryPushBack(actor); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddStandIn(StageStandIn&& standIn, Span<const uint16> worldLayers) noexcept {
        auto copied = standIn.worldLayers.TryAppend(worldLayers);
        return copied ? stage_.TryPushBack(Move(standIn)) : Move(copied);
    }

    Result<void> AddActor(uint8 stage, uint16 grid, StageStandIn& standIn) noexcept {
        HlodActorRecord record(allocator_);
        record.entity = HlodActorEntityId(standIn.layer, standIn.sourceCell);
        record.sourceCell = standIn.sourceCell;
        record.stage = stage;
        record.grid = grid;
        record.boundsMin = standIn.bounds.min;
        record.boundsMax = standIn.bounds.max;
        if (auto named = record.layer.TryAssign(standIn.layer, StringView()); !named) {
            return named;
        }

        for (const uint16 number : standIn.worldLayers) {
            SoftObjectRef<Object> layer(allocator_);
            if (auto named = layer.TryAssign(settings_.layers[number].layer.asset, StringView());
                !named) {
                return named;
            }

            if (auto added = record.worldLayers.TryPushBack(Move(layer)); !added) {
                return added;
            }
        }

        if (auto added = out_.data.actors.TryPushBack(Move(record)); !added) {
            return added;
        }

        return out_.standIns.TryPushBack(Move(standIn.planned));
    }

    Result<void> AddCell(const Guid& id, uint8 stage, StringView name,
                         const ContentHash& rows) noexcept {
        HlodCellRecord record(allocator_);
        record.cell = id;
        record.stage = stage;
        record.rows = rows;
        auto named = record.name.TryAssign(name);
        return named ? out_.data.cells.TryPushBack(Move(record)) : Move(named);
    }

    void SortCells(usize first) noexcept {
        algo::Sort(out_.data.cells.View().Slice(first, out_.data.cells.Size() - first),
                   [](const HlodCellRecord& left, const HlodCellRecord& right) noexcept {
                       return GuidLess(left.cell, right.cell);
                   });
    }

    Result<void> NoteUnusedParent(AssetId layer) noexcept {
        return out_.unusedParents.Contains(layer) ? Result<void>::Success()
                                                  : out_.unusedParents.TryPushBack(layer);
    }

    // 층과 격자의 짝은 몇 개뿐이라 차례로 찾는다. 없으면 uses_.Size()다.
    usize FindUse(uint8 stage, const StageStandIn& standIn) const noexcept {
        usize at = 0;
        while (at < uses_.Size() &&
               !(uses_[at].stage == stage && uses_[at].sourceGrid == standIn.sourceGrid &&
                 uses_[at].layer == standIn.layer)) {
            ++at;
        }

        return at;
    }

    const HlodLayerParent* FindLayer(AssetId layer) const noexcept {
        for (const HlodLayerParent& link : layers_) {
            if (link.layer == layer) {
                return &link;
            }
        }

        return nullptr;
    }

    const WorldStreamingSettings& settings_;
    NamePool& names_;
    const LevelStreamingOwners& owners_;
    const HlodCollectedSources& collected_;
    Span<const HlodLayerParent> layers_;
    HlodStandInPlan& out_;
    const HlodPartialChoice* partial_;
    Allocator& allocator_;
    // 보통 셀의 id다. 셀 번호 순이다.
    Array<Guid> cellIds_;
    Array<HlodGridUse> uses_;
    // HLOD 격자 번호마다 대신하는 보통 격자의 번호다.
    Array<uint32> sourceGrids_;
    // 지금 단계의 대신이다.
    Array<StageStandIn> stage_;
    HlodCellPlanSet cells_;
    // 앞 결과의 기록이다. partial_이 있을 때만 찬다.
    HashMap<Guid, const HlodActorRecord*> previous_;
};

} // namespace

Result<void> PlanHlodStandIns(const WorldStreamingSettings& settings, NamePool& names,
                              const LevelStreamingOwners& owners,
                              const HlodCollectedSources& collected,
                              Span<const HlodLayerParent> layers, HlodStandInPlan& out,
                              const HlodPartialChoice* partial) noexcept {
    out = HlodStandInPlan(out.standIns.GetAllocator());
    StandInPlanner planner(settings, names, owners, collected, layers, out, partial);
    return planner.Plan();
}

} // namespace rocks
