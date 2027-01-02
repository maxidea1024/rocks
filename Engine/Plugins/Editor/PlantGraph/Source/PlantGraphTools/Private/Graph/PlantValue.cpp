#include <Core/Move.h>
#include <PlantGraphTools/Distribution/PlantGraftPalette.h>
#include <PlantGraphTools/Graph/PlantValue.h>

// 노드가 낸 값이다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

Result<PlantValue> PlantValue::FromSeeds(Allocator& allocator, PlantSeeds&& seeds) noexcept {
    auto shared = SharedPtr<PlantSeeds>::TryMake(allocator, Move(seeds));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    PlantValue value;
    value.seeds_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::FromSkeleton(Allocator& allocator, PlantSkeleton&& skeleton,
                                            PlantSkeletonFault& fault) noexcept {
    fault = PlantSkeletonFault::None;
    auto grown = SharedPtr<Grown>::TryMake(allocator, allocator, Move(skeleton));
    if (!grown) {
        return Result<PlantValue>::Failure(grown.Error());
    }

    if (auto built = grown.Value()->tree.Build(grown.Value()->skeleton, fault); !built) {
        return Result<PlantValue>::Failure(built.Error());
    }

    PlantValue value;
    value.grown_ = Move(grown.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::FromBody(Allocator& allocator, PlantBody&& body,
                                        PlantSkeletonFault& fault) noexcept {
    fault = PlantSkeletonFault::None;
    auto shared = SharedPtr<Built>::TryMake(allocator, allocator, Move(body));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    if (auto built = shared.Value()->tree.Build(shared.Value()->body.skeleton, fault); !built) {
        return Result<PlantValue>::Failure(built.Error());
    }

    PlantValue value;
    value.built_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::FromPalette(Allocator& allocator, PlantPalette&& palette) noexcept {
    auto shared = SharedPtr<PlantPalette>::TryMake(allocator, Move(palette));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    PlantValue value;
    value.palette_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::FromGraftPalette(Allocator& allocator,
                                                PlantGraftPalette&& palette) noexcept {
    auto shared = SharedPtr<PlantGraftPalette>::TryMake(allocator, Move(palette));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    PlantValue value;
    value.grafts_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::WithFoliage(Allocator& allocator,
                                           PlantFoliage&& foliage) const noexcept {
    auto shared = SharedPtr<PlantFoliage>::TryMake(allocator, Move(foliage));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    PlantValue value = *this;
    value.foliage_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

Result<PlantValue> PlantValue::WithBones(Allocator& allocator, PlantBones&& bones) const noexcept {
    auto shared = SharedPtr<PlantBones>::TryMake(allocator, Move(bones));
    if (!shared) {
        return Result<PlantValue>::Failure(shared.Error());
    }

    PlantValue value = *this;
    value.bones_ = Move(shared.Value());
    return Result<PlantValue>::Success(Move(value));
}

PlantValue PlantValue::FromLayer(SharedPtr<const PlantGrowthLayer> layer) noexcept {
    PlantValue value;
    value.layer_ = Move(layer);
    return value;
}

PlantValue PlantValue::FromLayer(SharedPtr<const PlantBodyLayer> layer) noexcept {
    PlantValue value;
    value.bodyLayer_ = Move(layer);
    return value;
}

PlantValue PlantValue::FromLayer(SharedPtr<const PlantDistributionLayer> layer) noexcept {
    PlantValue value;
    value.distributionLayer_ = Move(layer);
    return value;
}

usize PlantValue::ByteSize() const noexcept {
    // 설정 묶음은 그것을 받는 노드의 설정보다 작다.
    usize bytes = layer_ ? sizeof(PlantGrowerSettings) : 0;
    bytes += bodyLayer_ ? sizeof(PlantMeshBuilderSettings) : 0;
    bytes += distributionLayer_ ? sizeof(PlantDistributionSettings) : 0;
    bytes += foliage_ ? foliage_->ByteSize() : 0;
    bytes += bones_ ? bones_->ByteSize() : 0;
    bytes += palette_
                 ? sizeof(PlantPalette) + palette_->entries.Capacity() * sizeof(PlantPaletteEntry)
                 : 0;
    if (grafts_) {
        bytes +=
            sizeof(PlantGraftPalette) + grafts_->items.Capacity() * sizeof(PlantGraftPaletteItem);
        for (const PlantGraftPaletteItem& item : grafts_->items) {
            bytes += item.plant.ByteSize();
        }
    }

    if (seeds_) {
        bytes += seeds_->points.Capacity() * sizeof(PlantSeedPoint);
    }

    if (grown_) {
        bytes += grown_->skeleton.ByteSize() + grown_->tree.ByteSize();
    }

    if (built_) {
        bytes += built_->body.ByteSize() + built_->tree.ByteSize();
    }

    return bytes;
}

} // namespace rocks::plant
