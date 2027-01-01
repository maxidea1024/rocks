#include <Core/Move.h>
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

PlantValue PlantValue::FromLayer(SharedPtr<const PlantGrowthLayer> layer) noexcept {
    PlantValue value;
    value.layer_ = Move(layer);
    return value;
}

usize PlantValue::ByteSize() const noexcept {
    // 설정 묶음은 모두 Grower의 설정보다 작다.
    usize bytes = layer_ ? sizeof(PlantGrowerSettings) : 0;
    if (seeds_) {
        bytes += seeds_->points.Capacity() * sizeof(PlantSeedPoint);
    }

    if (grown_) {
        bytes += grown_->skeleton.ByteSize() + grown_->tree.ByteSize();
    }

    return bytes;
}

} // namespace rocks::plant
