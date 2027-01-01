#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/InsertOutcome.h>
#include <Core/Move.h>
#include <LevelAssets/StreamingActorDescriptor.h>
#include <WorldStreamingEditor/HlodCellPlanner.h>
#include <WorldStreamingEditor/StreamingCellId.h>
#include <WorldStreamingEditor/StreamingPartition.h>

namespace rocks {

namespace hlod_cell_planner {

// PlanHlodCells 한 번의 계산이다.
class HlodCellPlanner {
public:
    HlodCellPlanner(const HlodCellPlanInput& input, HlodCellPlanSet& out) noexcept
        : input_(input), out_(out), allocator_(out.cells.GetAllocator()), settings_(allocator_),
          cellNumbers_(allocator_), stageSources_(allocator_) {
    }

    Result<void> Plan() noexcept {
        if (auto prepared = Prepare(); !prepared) {
            return prepared;
        }

        // 앞 단계의 셀 번호 구간이다. 단계 0의 앞은 보통 셀이다.
        uint32 sourceFirst = 0;
        uint32 sourceEnd = NextCellNumber();
        usize grid = 0;
        usize actorFirst = 0;
        for (uint32 stage = 0; grid < input_.grids.Size(); ++stage) {
            usize actorEnd = actorFirst;
            while (actorEnd < input_.actors.Size() && input_.actors[actorEnd].stage == stage) {
                ++actorEnd;
            }

            if (auto found = FindSources(actorFirst, actorEnd, sourceFirst, sourceEnd); !found) {
                return found;
            }

            const uint32 stageFirst = NextCellNumber();
            for (; grid < input_.grids.Size() && input_.grids[grid].stage == stage; ++grid) {
                if (auto planned = PlanGrid(static_cast<uint16>(grid), actorFirst); !planned) {
                    return planned;
                }
            }

            sourceFirst = stageFirst;
            sourceEnd = NextCellNumber();
            actorFirst = actorEnd;
        }

        return Result<void>::Success();
    }

private:
    uint32 NextCellNumber() const noexcept {
        return static_cast<uint32>(input_.sourceCells.Size() + out_.cells.Size());
    }

    // 입력을 보고, 층 목록과 보통 셀의 번호 표를 만든다.
    Result<void> Prepare() noexcept {
        if (input_.layerTypes.Size() != input_.settings.layers.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 1; index < input_.grids.Size(); ++index) {
            if (input_.grids[index - 1].stage > input_.grids[index].stage) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        for (usize index = 0; index < input_.actors.Size(); ++index) {
            const HlodActorRecord& actor = input_.actors[index];
            if (actor.grid >= input_.grids.Size() ||
                input_.grids[actor.grid].stage != actor.stage ||
                (index != 0 && input_.actors[index - 1].stage > actor.stage)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        }

        for (const WorldLayerEntry& source : input_.settings.layers) {
            WorldLayerEntry entry(allocator_);
            entry.initialState = source.initialState;
            entry.parent = source.parent;
            entry.priority = source.priority;
            if (auto copied = entry.layer.TryAssign(source.layer); !copied) {
                return copied;
            }

            if (auto added = settings_.layers.TryPushBack(Move(entry)); !added) {
                return added;
            }
        }

        for (usize index = 0; index < input_.sourceCells.Size(); ++index) {
            if (auto noted = NoteCell(input_.sourceCells[index], static_cast<uint32>(index));
                !noted) {
                return noted;
            }
        }

        return Result<void>::Success();
    }

    Result<void> NoteCell(const Guid& id, uint32 number) noexcept {
        auto inserted = cellNumbers_.Insert(id, number);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return inserted.Value() == InsertOutcome::Inserted
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::CorruptData);
    }

    // [first, end) Actor의 소스 셀 번호를 stageSources_에 적는다. [sourceFirst, sourceEnd) 밖이면
    // 대신할 셀이 없는 것이다.
    Result<void> FindSources(usize first, usize end, uint32 sourceFirst,
                             uint32 sourceEnd) noexcept {
        stageSources_.Clear();
        for (usize index = first; index < end; ++index) {
            const uint32* number = cellNumbers_.Find(input_.actors[index].sourceCell);
            const bool found = number != nullptr && *number >= sourceFirst && *number < sourceEnd;
            if (auto added = stageSources_.TryPushBack(found ? *number : NoSource); !added) {
                return added;
            }

            if (!found) {
                if (auto dropped = out_.dropped.TryPushBack(static_cast<uint32>(index)); !dropped) {
                    return dropped;
                }
            }
        }

        return Result<void>::Success();
    }

    // 격자 하나의 Actor를 나눈다. actorFirst는 이 단계의 첫 Actor다. 한 격자에는 한 단계만 들고
    // HlodActor는 서로 참조하지 않으므로 격자마다 나눠도 함께 나눈 것과 같다.
    Result<void> PlanGrid(uint16 grid, usize actorFirst) noexcept {
        const HlodGridRecord& record = input_.grids[grid];
        Array<StreamingActorDescriptor> rows(allocator_);
        Array<uint32> rowActors(allocator_);
        for (usize offset = 0; offset < stageSources_.Size(); ++offset) {
            const HlodActorRecord& actor = input_.actors[actorFirst + offset];
            if (actor.grid != grid || stageSources_[offset] == NoSource) {
                continue;
            }

            if (auto added = AddRow(actor, record.spatiallyLoaded, rows); !added) {
                return added;
            }

            if (auto added = rowActors.TryPushBack(static_cast<uint32>(actorFirst + offset));
                !added) {
                return added;
            }
        }

        settings_.mainGrid = record.grid;
        StreamingPartition partition(allocator_);
        StreamingPartitionInput input{settings_, input_.names, input_.layerTypes, rows.View()};
        input.persistentRowsInCells = true;
        auto built = BuildStreamingPartition(input, partition);
        for (StreamingPartitionIssue issue : partition.issues) {
            issue.row = rowActors[issue.row];
            if (auto added = out_.issues.TryPushBack(issue); !added) {
                return added;
            }
        }

        if (!built) {
            return built;
        }

        for (StreamingCellPlan& cell : partition.cells) {
            if (auto added = AddCell(Move(cell), grid, actorFirst, rowActors.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddRow(const HlodActorRecord& actor, bool spatiallyLoaded,
                        Array<StreamingActorDescriptor>& rows) noexcept {
        StreamingActorDescriptor row(allocator_);
        row.entity = actor.entity;
        row.boundsMin = actor.boundsMin;
        row.boundsMax = actor.boundsMax;
        row.spatiallyLoaded = spatiallyLoaded;
        for (const SoftObjectRef<Object>& layer : actor.worldLayers) {
            if (auto added = row.worldLayers.TryPushBack(layer.asset); !added) {
                return added;
            }
        }

        return rows.TryPushBack(Move(row));
    }

    Result<void> AddCell(StreamingCellPlan&& cell, uint16 grid, usize actorFirst,
                         Span<const uint32> rowActors) noexcept {
        HlodCellPlan plan(allocator_);
        plan.stage = input_.grids[grid].stage;
        // 이때 settings_의 주 격자가 이 격자다.
        auto id = StreamingCellPlanId(allocator_, input_.names, settings_, cell, plan.stage);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        plan.id = id.Value();
        plan.cell = Move(cell);
        plan.cell.grid = grid;
        for (uint32& row : plan.cell.rows) {
            row = rowActors[row];
            const HlodCellSource source{input_.actors[row].entity, stageSources_[row - actorFirst]};
            if (auto added = plan.sources.TryPushBack(source); !added) {
                return added;
            }
        }

        if (auto noted = NoteCell(plan.id, NextCellNumber()); !noted) {
            return noted;
        }

        return out_.cells.TryPushBack(Move(plan));
    }

    static constexpr uint32 NoSource = NumericLimits<uint32>::Max();

    const HlodCellPlanInput& input_;
    HlodCellPlanSet& out_;
    Allocator& allocator_;
    // 맵의 층과, 주 격자 자리에 지금 나누는 HLOD 격자를 둔 설정이다.
    WorldStreamingSettings settings_;
    // 셀 id의 번호다.
    HashMap<Guid, uint32> cellNumbers_;
    // 지금 단계의 Actor마다의 소스 셀 번호다. 없으면 NoSource다.
    Array<uint32> stageSources_;
};

} // namespace hlod_cell_planner

Result<void> PlanHlodCells(const HlodCellPlanInput& input, HlodCellPlanSet& out) noexcept {
    out.cells.Clear();
    out.dropped.Clear();
    out.issues.Clear();

    hlod_cell_planner::HlodCellPlanner planner(input, out);
    auto planned = planner.Plan();
    if (!planned) {
        out.cells.Clear();
        out.dropped.Clear();
    }

    return planned;
}

} // namespace rocks
