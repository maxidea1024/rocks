#include "StreamingCellTable.h"
#include "StreamingDebugDraw.h"
#include "WorldStreamingConfig.h"
#include "WorldStreamingNames.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <WorldStreaming/StreamingVolume.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// 월드 스트리밍 진단이다(Docs/Design/WorldStreaming 4.13절): 상태 설명과 콘솔 명령
// world_streaming.dump, 디버그 그리기, Trace 계수.
namespace rocks {

namespace {

constexpr StringView DumpCommandName = "world_streaming.dump";

Result<void> AppendName(World& world, Name name, StringBuilderBase& out) noexcept {
    NamePool* names = world.Objects().Names();
    if (name.IsNone() || names == nullptr) {
        return out.TryAppend("-");
    }

    auto acquired = names->Acquire(name);
    return acquired ? out.TryAppend(acquired.Value().View()) : out.TryAppend("-");
}

Result<void> AppendSource(World& world, const StreamingSource& source,
                          StringBuilderBase& out) noexcept {
    if (auto added = out.TryAppend("  source "); !added) {
        return added;
    }

    if (auto added = AppendName(world, source.name, out); !added) {
        return added;
    }

    return out.TryAppendFormat(
        " at ({:.0f}, {:.0f}, {:.0f}) wants {} priority {}{}\n", source.location.x,
        source.location.y, source.location.z,
        source.targetState == StreamingSourceTargetState::Loaded ? StringView("Loaded")
                                                                 : StringView("Activated"),
        source.priority, source.blockOnSlowLoading ? StringView(" blocking") : StringView());
}

Result<void> RunDump(cvar::CommandContext& context, StringView) noexcept {
    const auto* streaming = context.Target<WorldStreamingSubsystem>();
    if (streaming == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> text(context.GetAllocator());
    if (auto described = streaming->Describe(text); !described) {
        return described;
    }

    return context.Write(text.View());
}

} // namespace

Result<void> WorldStreamingSubsystem::AddDumpCommand(World& world) noexcept {
    if (world.Settings() == nullptr) {
        return Result<void>::Success();
    }

    config::DynamicCommandDefinition command;
    command.name = DumpCommandName;
    command.help = "Print the streaming sources, layers and cells of the newest streaming world.";
    command.category = "World Streaming";
    command.invoke = &RunDump;
    return world.Settings()->AddCommandHandler(command, *this);
}

void WorldStreamingSubsystem::RemoveDumpCommand(World& world) noexcept {
    if (world.Settings() != nullptr) {
        // 더하지 못한 것을 빼면 NotFound이고 아무 일도 없다.
        (void)world.Settings()->RemoveCommandHandler(DumpCommandName, *this);
    }
}

Result<void> WorldStreamingSubsystem::DescribeLayers(StringBuilderBase& out) const noexcept {
    for (usize index = 0; index < layers_.Count(); ++index) {
        const WorldLayerStates::LayerStatus layer = layers_.Status(index);
        const bool runtime = layer.type == WorldLayerType::Runtime;
        if (auto added = out.TryAppendFormat("  layer {} {} effective {}\n", layer.asset,
                                             runtime ? detail::WorldLayerStateName(layer.state)
                                                     : StringView("Editor"),
                                             detail::WorldLayerStateName(layer.effective));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WorldStreamingSubsystem::DescribeCell(uint32 cell,
                                                   StringBuilderBase& out) const noexcept {
    const StreamingCellInfo& info = index_.Cells()[cell];
    StreamingCellDemand demand;
    if (cell < selection_.Demands().Size()) {
        demand = selection_.Demands()[cell];
    }

    if (auto added =
            out.TryAppendFormat("  cell {} {} {} wants {} grid {} level {} order {:.3f}", cell,
                                info.name.View(), detail::StreamingCellStateName(CellState(cell)),
                                detail::StreamingCellTargetName(demand.target), info.grid,
                                info.hierarchyLevel, demand.spatialOrder);
        !added) {
        return added;
    }

    if (demand.ratio != NoStreamingRatio) {
        if (auto added = out.TryAppendFormat(" distance {:.3f}", demand.ratio); !added) {
            return added;
        }
    }

    if (IsCellHeld(cell)) {
        if (auto added = out.TryAppend(" held"); !added) {
            return added;
        }
    }

    if (CellError(cell) != ErrorCode::None) {
        if (auto added =
                out.TryAppendFormat(" error {}", StringView(ErrorCodeName(CellError(cell))));
            !added) {
            return added;
        }
    }

    return out.TryAppend("\n");
}

Result<void> WorldStreamingSubsystem::Describe(StringBuilderBase& out) const noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const detail::StreamingCellCounts counts = table_->Counts();
    if (auto added = out.TryAppendFormat(
            "World streaming of {}: {} {} performance {}\n"
            "  cells {} loading {} loaded {} activated {} failed {} held {}\n",
            world_->Name(), detail::StreamingStateName(state_), detail::StreamingModeName(mode_),
            detail::StreamingPerformanceName(performance_), index_.Cells().Size(), counts.loading,
            counts.loaded, counts.activated, counts.failed, counts.held);
        !added) {
        return added;
    }

    for (const StreamingSource& source : usedSources_) {
        if (auto added = AppendSource(*world_, source, out); !added) {
            return added;
        }
    }

    if (auto added = DescribeLayers(out); !added) {
        return added;
    }

    for (uint32 cell = 0; cell < index_.Cells().Size(); ++cell) {
        if (CellState(cell) == StreamingCellState::Unloaded &&
            CellTarget(cell) == StreamingCellTarget::Unloaded) {
            continue;
        }

        if (auto added = DescribeCell(cell, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void WorldStreamingSubsystem::DrawDebug(World& world) const noexcept {
    const detail::StreamingDebugDrawMode mode = ReadStreamingDebugDrawMode(world);
    if (mode == detail::StreamingDebugDrawMode::Off) {
        return;
    }

    for (uint32 cell = 0; cell < index_.Cells().Size(); ++cell) {
        const StreamingCellInfo& info = index_.Cells()[cell];
        const StreamingCellState state = CellState(cell);
        if (state == StreamingCellState::Unloaded &&
            CellTarget(cell) == StreamingCellTarget::Unloaded) {
            continue;
        }

        const Optional<Color> layerColor =
            info.layers.IsEmpty() ? Optional<Color>() : source_->DebugLayerColor(info.layers[0]);
        const bool is2D = info.spatial && index_.Grid(info.grid).is2D;
        detail::DrawStreamingCell(world, info, is2D, state, mode, layerColor);
    }

    if (mode != detail::StreamingDebugDrawMode::CellsAndSources) {
        return;
    }

    for (const StreamingSource& source : usedSources_) {
        for (uint32 grid = 0; grid < index_.GridCount(); ++grid) {
            if (!SelectsStreamingGrid(source, index_.Grid(grid).name)) {
                continue;
            }

            for (uint32 shape = 0; shape < StreamingVolumeCount(source); ++shape) {
                if (const auto volume = MakeStreamingVolume(source, index_.Grid(grid), shape)) {
                    detail::DrawStreamingVolume(world, volume.Value());
                }
            }
        }
    }
}

} // namespace rocks
