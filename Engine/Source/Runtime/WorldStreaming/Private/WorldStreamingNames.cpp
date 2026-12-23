#include "WorldStreamingNames.h"

namespace rocks::detail {

StringView StreamingStateName(WorldStreamingState state) noexcept {
    switch (state) {
    case WorldStreamingState::Idle:
        return "Idle";
    case WorldStreamingState::Starting:
        return "Starting";
    case WorldStreamingState::Running:
        return "Running";
    case WorldStreamingState::Failed:
        break;
    }

    return "Failed";
}

StringView StreamingModeName(WorldStreamingMode mode) noexcept {
    switch (mode) {
    case WorldStreamingMode::BySources:
        return "BySources";
    case WorldStreamingMode::AllCells:
        return "AllCells";
    case WorldStreamingMode::AllCellsWithoutClientOnly:
        break;
    }

    return "AllCellsWithoutClientOnly";
}

StringView StreamingCellStateName(StreamingCellState state) noexcept {
    switch (state) {
    case StreamingCellState::Unloaded:
        return "Unloaded";
    case StreamingCellState::Loading:
        return "Loading";
    case StreamingCellState::Loaded:
        return "Loaded";
    case StreamingCellState::Activated:
        return "Activated";
    case StreamingCellState::Failed:
        break;
    }

    return "Failed";
}

StringView StreamingCellTargetName(StreamingCellTarget target) noexcept {
    switch (target) {
    case StreamingCellTarget::Unloaded:
        return "Unloaded";
    case StreamingCellTarget::Loaded:
        return "Loaded";
    case StreamingCellTarget::Activated:
        break;
    }

    return "Activated";
}

StringView WorldLayerStateName(WorldLayerState state) noexcept {
    switch (state) {
    case WorldLayerState::Unloaded:
        return "Unloaded";
    case WorldLayerState::Loaded:
        return "Loaded";
    case WorldLayerState::Activated:
        break;
    }

    return "Activated";
}

StringView StreamingPerformanceName(StreamingPerformance performance) noexcept {
    switch (performance) {
    case StreamingPerformance::Good:
        return "Good";
    case StreamingPerformance::Slow:
        return "Slow";
    case StreamingPerformance::Critical:
        return "Critical";
    case StreamingPerformance::Immediate:
        break;
    }

    return "Immediate";
}

} // namespace rocks::detail
