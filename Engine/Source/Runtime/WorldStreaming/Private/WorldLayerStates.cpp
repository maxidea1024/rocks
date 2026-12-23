#include <WorldStreaming/WorldLayerStates.h>

namespace rocks {

namespace {

StreamingCellTarget TargetOf(WorldLayerState state) noexcept {
    switch (state) {
    case WorldLayerState::Unloaded:
        return StreamingCellTarget::Unloaded;
    case WorldLayerState::Loaded:
        return StreamingCellTarget::Loaded;
    case WorldLayerState::Activated:
        break;
    }

    return StreamingCellTarget::Activated;
}

} // namespace

Result<void> ResolveWorldLayerStates(Span<const WorldLayerEntry> layers,
                                     Span<const WorldLayerState> states,
                                     Array<WorldLayerState>& effective) noexcept {
    if (layers.Size() != states.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = effective.TryResize(layers.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        const int32 parent = layers[index].parent;
        effective[index] = states[index];
        if (parent == NoWorldLayerParent) {
            continue;
        }

        if (parent < 0 || static_cast<usize>(parent) >= index) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 부모가 앞에 있어 이미 실효 상태다.
        if (effective[static_cast<usize>(parent)] < effective[index]) {
            effective[index] = effective[static_cast<usize>(parent)];
        }
    }

    return Result<void>::Success();
}

StreamingCellTarget StreamingCellLayerTarget(const StreamingCellInfo& cell,
                                             Span<const WorldLayerState> effective,
                                             WorldLayerOperator layerOperator) noexcept {
    if (cell.layers.IsEmpty()) {
        return StreamingCellTarget::Activated;
    }

    const bool any = layerOperator == WorldLayerOperator::Or;
    WorldLayerState merged = effective[cell.layers[0]];
    for (const uint16 layer : cell.layers) {
        const WorldLayerState state = effective[layer];
        if (any ? merged < state : state < merged) {
            merged = state;
        }
    }

    return TargetOf(merged);
}

} // namespace rocks
