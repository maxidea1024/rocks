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

WorldLayerStates::WorldLayerStates(Allocator& allocator) noexcept
    : layers_(allocator), effective_(allocator), marked_(allocator), changes_(allocator) {
}

void WorldLayerStates::Clear() noexcept {
    layers_.Clear();
    effective_.Clear();
    marked_.Clear();
    changes_.Clear();
    taken_ = 0;
}

Result<void> WorldLayerStates::Start(Span<const WorldLayerEntry> layers,
                                     Span<const WorldLayerType> types) noexcept {
    Clear();
    auto added = AddLayers(layers, types);
    if (!added) {
        Clear();
    }

    return added;
}

Result<void> WorldLayerStates::AddLayers(Span<const WorldLayerEntry> layers,
                                         Span<const WorldLayerType> types) noexcept {
    if (layers.Size() != types.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = effective_.TryResize(layers.Size()); !sized) {
        return sized;
    }

    if (auto sized = marked_.TryResize(layers.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        const WorldLayerEntry& entry = layers[index];
        const bool parentComesFirst = entry.parent >= 0 && static_cast<usize>(entry.parent) < index;
        if (entry.parent != NoWorldLayerParent && !parentComesFirst) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = layers_.TryPushBack(
                Layer{entry.layer.asset, entry.parent, types[index], entry.initialState});
            !added) {
            return added;
        }

        effective_[index] = Resolve(index);
    }

    return Result<void>::Success();
}

WorldLayerState WorldLayerStates::Resolve(usize index) const noexcept {
    const Layer& layer = layers_[index];
    const WorldLayerState inherited = layer.parent == NoWorldLayerParent
                                          ? WorldLayerState::Activated
                                          : effective_[static_cast<usize>(layer.parent)];
    if (layer.type != WorldLayerType::Runtime) {
        return inherited;
    }

    return layer.state < inherited ? layer.state : inherited;
}

WorldLayerStates::LayerStatus WorldLayerStates::Status(usize index) const noexcept {
    const Layer& layer = layers_[index];
    return {layer.asset, layer.type, layer.state, effective_[index]};
}

Result<usize> WorldLayerStates::FindRuntimeLayer(AssetId layer) const noexcept {
    for (usize index = 0; index < layers_.Size(); ++index) {
        if (layers_[index].asset == layer) {
            return layers_[index].type == WorldLayerType::Runtime
                       ? Result<usize>::Success(index)
                       : Result<usize>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<usize>::Failure(ErrorCode::NotFound);
}

Result<void> WorldLayerStates::Set(AssetId layer, WorldLayerState state, bool recursive) noexcept {
    if (state != WorldLayerState::Unloaded && state != WorldLayerState::Loaded &&
        state != WorldLayerState::Activated) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindRuntimeLayer(layer);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 바꾸기 시작한 뒤에는 실패하지 않게 알림 자리를 먼저 확보한다.
    if (auto reserved = changes_.TryReserve(changes_.Size() + layers_.Size()); !reserved) {
        return reserved;
    }

    const usize first = found.Value();
    layers_[first].state = state;
    marked_[first] = true;
    // 부모가 늘 앞에 있어 한 번 훑으면 자손까지 닿는다.
    for (usize index = first; index < layers_.Size(); ++index) {
        Layer& each = layers_[index];
        if (index != first) {
            marked_[index] = recursive && each.parent != NoWorldLayerParent &&
                             static_cast<usize>(each.parent) >= first &&
                             marked_[static_cast<usize>(each.parent)];
        }

        if (marked_[index]) {
            each.state = state;
        }

        const WorldLayerState previous = effective_[index];
        effective_[index] = Resolve(index);
        if (effective_[index] != previous && each.type == WorldLayerType::Runtime) {
            (void)changes_.TryPushBack(WorldLayerChange{each.asset, previous, effective_[index]});
        }
    }

    return Result<void>::Success();
}

Result<WorldLayerState> WorldLayerStates::Get(AssetId layer) const noexcept {
    auto found = FindRuntimeLayer(layer);
    return found ? Result<WorldLayerState>::Success(layers_[found.Value()].state)
                 : Result<WorldLayerState>::Failure(found.Error());
}

Result<WorldLayerState> WorldLayerStates::GetEffective(AssetId layer) const noexcept {
    auto found = FindRuntimeLayer(layer);
    return found ? Result<WorldLayerState>::Success(effective_[found.Value()])
                 : Result<WorldLayerState>::Failure(found.Error());
}

bool WorldLayerStates::TakeChange(WorldLayerChange& out) noexcept {
    if (taken_ == changes_.Size()) {
        return false;
    }

    out = changes_[taken_];
    ++taken_;
    if (taken_ == changes_.Size()) {
        changes_.Clear();
        taken_ = 0;
    }

    return true;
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
