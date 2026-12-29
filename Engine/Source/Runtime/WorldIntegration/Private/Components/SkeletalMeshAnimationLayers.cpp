#include "SkeletalMeshAnimationLayers.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <Base/Compiler.h>
#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks {

namespace skeletal_mesh_animation_layers {

using SlotMask = SkeletalMeshAnimationLayers::SlotMask;

constexpr SlotMask MaskOf(uint32 slot) noexcept {
    return SlotMask{1} << slot;
}

// 쓰지 않는 첫 자리다. 하나는 있어야 한다.
uint32 FirstFree(SlotMask used) noexcept {
    uint32 slot = 0;
    while ((used & MaskOf(slot)) != 0) {
        ++slot;
    }

    return slot;
}

bool HasSlot(const SkeletalMeshAnimationLayer* layer) noexcept {
    return layer != nullptr && layer->slot != SkeletalMeshAnimationLayer::NoSlot;
}

usize CountUsed(SlotMask used) noexcept {
    usize count = 0;
    for (; used != 0; used &= used - 1) {
        ++count;
    }

    return count;
}

} // namespace skeletal_mesh_animation_layers

Result<void>
SkeletalMeshAnimationLayers::Choose(Span<const SkeletalMeshLayerChange> changes) noexcept {
    using namespace skeletal_mesh_animation_layers;
    // 바꾼 뒤에 쓸 자리의 수다.
    usize count = CountUsed(used_);
    for (const SkeletalMeshLayerChange& change : changes) {
        const SkeletalMeshAnimationLayer* const waiting = Find(change.path, false);
        if (waiting != nullptr && waiting->graph == change.graph) {
            continue;
        }

        count -= HasSlot(waiting) ? 1 : 0;
        count += change.graph.IsNull() || change.graph == ShownGraph(change.path) ? 0 : 1;
    }

    if (count > ComponentAnimationLayerAssetSlotCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = layers_.TryReserve(layers_.Size() + changes.Size()); !reserved) {
        return reserved;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 고른 경로마다 하나까지 생긴다. 버린 경로의 것은 다시 고를 때까지 남는다.
    if (auto reserved = failures_.TryReserve(failures_.Size() + layers_.Size() + changes.Size());
        !reserved) {
        return reserved;
    }
#endif

    // 여기부터 실패하지 않는다.
    const uint32 group = ++lastGroup_;
    for (const SkeletalMeshLayerChange& change : changes) {
        if (const SkeletalMeshLayerFailure* const failure = FindFailure(change.path)) {
            (void)failures_.TryRemoveAt(static_cast<usize>(failure - failures_.Data()));
        }

        SkeletalMeshAnimationLayer* const waiting = Find(change.path, false);
        if (waiting != nullptr && waiting->graph == change.graph) {
            waiting->group = group;
        } else if (waiting != nullptr) {
            Remove(*waiting);
        }
    }

    for (const SkeletalMeshLayerChange& change : changes) {
        if (Find(change.path, false) != nullptr || change.graph == ShownGraph(change.path)) {
            continue;
        }

        SkeletalMeshAnimationLayer layer;
        layer.path = change.path;
        layer.graph = change.graph;
        layer.group = group;
        if (!change.graph.IsNull()) {
            layer.slot = FirstFree(used_);
            used_ |= MaskOf(layer.slot);
        }

        (void)layers_.TryPushBack(Move(layer));
    }

    return Result<void>::Success();
}

AssetId SkeletalMeshAnimationLayers::ShownGraph(Name path) const noexcept {
    const SkeletalMeshAnimationLayer* const shown = Find(path, true);
    return shown != nullptr ? shown->graph : AssetId{};
}

void SkeletalMeshAnimationLayers::Show(SkeletalMeshAnimationLayer& layer) noexcept {
    ROCKS_ASSERT(!layer.isShown && layer.IsLoaded());
    const Name path = layer.path;
    if (SkeletalMeshAnimationLayer* const shown = Find(path, true)) {
        Remove(*shown);
    }

    // 앞의 것을 없애면서 자리가 옮겨졌을 수 있다.
    SkeletalMeshAnimationLayer& chosen = *Find(path, false);
    if (chosen.graph.IsNull()) {
        Remove(chosen);
        return;
    }

    chosen.isShown = true;
}

void SkeletalMeshAnimationLayers::Remove(SkeletalMeshAnimationLayer& layer) noexcept {
    if (layer.slot != SkeletalMeshAnimationLayer::NoSlot) {
        const SlotMask mask = skeletal_mesh_animation_layers::MaskOf(layer.slot);
        used_ &= ~mask;
        released_ |= mask;
    }

    (void)layers_.TryRemoveAt(static_cast<usize>(&layer - layers_.Data()));
}

void SkeletalMeshAnimationLayers::NoteFailure(
    [[maybe_unused]] const SkeletalMeshLayerFailure& failure) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    for (SkeletalMeshLayerFailure& noted : failures_) {
        if (noted.path == failure.path) {
            noted = failure;
            return;
        }
    }

    (void)failures_.TryPushBack(failure);
#endif
}

void SkeletalMeshAnimationLayers::ForgetFailure(Name path, AssetId graph) noexcept {
    const SkeletalMeshLayerFailure* const failure = FindFailure(path);
    if (failure != nullptr && failure->graph == graph) {
        (void)failures_.TryRemoveAt(static_cast<usize>(failure - failures_.Data()));
    }
}

const SkeletalMeshLayerFailure* SkeletalMeshAnimationLayers::FindFailure(Name path) const noexcept {
    for (const SkeletalMeshLayerFailure& failure : failures_) {
        if (failure.path == path) {
            return &failure;
        }
    }

    return nullptr;
}

void SkeletalMeshAnimationLayers::Clear() noexcept {
    layers_.Clear();
    failures_.Clear();
    released_ |= used_;
    used_ = 0;
}

void SkeletalMeshAnimationLayers::ForgetData() noexcept {
    for (usize index = layers_.Size(); index-- > 0;) {
        SkeletalMeshAnimationLayer& layer = layers_[index];
        const bool isReplaced = layer.isShown && Find(layer.path, false) != nullptr;
        if (isReplaced) {
            Remove(layer);
        }
    }

    // 되돌리는 것은 되돌릴 대상과 함께 사라진다.
    for (usize index = layers_.Size(); index-- > 0;) {
        SkeletalMeshAnimationLayer& layer = layers_[index];
        if (layer.graph.IsNull()) {
            Remove(layer);
            continue;
        }

        // 받아들였던 것은 다시 거부돼도 기억해 둔다. 이미 알린 거부도 다시 알리지 않는다.
        layer.SetData({});
        layer.group = ++lastGroup_;
        layer.isShown = false;
        layer.isRequested = false;
    }

    released_ |= used_;
}

void SkeletalMeshAnimationLayers::SortByDepth(NamePool& names) noexcept {
    for (SkeletalMeshAnimationLayer& layer : layers_) {
        layer.depth = AnimationPathDepth(names, layer.path);
    }

    for (usize sorted = 1; sorted < layers_.Size(); ++sorted) {
        for (usize index = sorted; index > 0 && layers_[index].depth < layers_[index - 1].depth;
             --index) {
            SkeletalMeshAnimationLayer moved = Move(layers_[index]);
            layers_[index] = Move(layers_[index - 1]);
            layers_[index - 1] = Move(moved);
        }
    }
}

void SkeletalMeshAnimationLayers::MarkBlocked(NamePool* names) const noexcept {
    for (const SkeletalMeshAnimationLayer& layer : layers_) {
        layer.isBlocked = !layer.isShown && !layer.IsLoaded();
    }

    const auto waitsFor = [names](const SkeletalMeshAnimationLayer& layer,
                                  const SkeletalMeshAnimationLayer& other) noexcept {
        return other.isBlocked &&
               (other.group == layer.group ||
                (names != nullptr && IsInsideAnimationPath(*names, layer.path, other.path)));
    };
    // 막힌 것이 다른 묶음을 막고, 그것이 또 다른 묶음을 막는다. 늘지 않을 때까지 되풀이한다.
    for (bool changed = true; changed;) {
        changed = false;
        for (const SkeletalMeshAnimationLayer& layer : layers_) {
            for (usize other = 0; !layer.isShown && !layer.isBlocked && other < layers_.Size();
                 ++other) {
                layer.isBlocked = waitsFor(layer, layers_[other]);
                changed = changed || layer.isBlocked;
            }
        }
    }
}

SkeletalMeshAnimationLayer* SkeletalMeshAnimationLayers::FirstReady() noexcept {
    for (SkeletalMeshAnimationLayer& layer : layers_) {
        if (!layer.isShown && !layer.isBlocked) {
            return &layer;
        }
    }

    return nullptr;
}

void SkeletalMeshAnimationLayers::ReleaseBindings() noexcept {
    for (SkeletalMeshAnimationLayer& layer : layers_) {
        layer.binding = nullptr;
        layer.rejectedBinding = nullptr;
    }
}

SkeletalMeshAnimationLayer* SkeletalMeshAnimationLayers::Find(Name path, bool isShown) noexcept {
    for (SkeletalMeshAnimationLayer& layer : layers_) {
        if (layer.path == path && layer.isShown == isShown) {
            return &layer;
        }
    }

    return nullptr;
}

const SkeletalMeshAnimationLayer* SkeletalMeshAnimationLayers::Find(Name path,
                                                                    bool isShown) const noexcept {
    for (const SkeletalMeshAnimationLayer& layer : layers_) {
        if (layer.path == path && layer.isShown == isShown) {
            return &layer;
        }
    }

    return nullptr;
}

SkeletalMeshAnimationLayer* SkeletalMeshAnimationLayers::FindSlot(uint32 slot) noexcept {
    for (SkeletalMeshAnimationLayer& layer : layers_) {
        if (layer.slot == slot) {
            return &layer;
        }
    }

    return nullptr;
}

} // namespace rocks
