#include <Core/Move.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 칠 layer weight 정적 값의 정규형이다(Docs/Design/Terrain 14.6.2절).
namespace rocks::material {

namespace {

// (이름 byte, 번호) 순서다. 음수면 left가 앞이고 0이면 같다.
int32 CompareLayerWeights(const MaterialStaticLayerWeight& left,
                          const MaterialStaticLayerWeight& right) noexcept {
    const int32 name = StringView::CompareBytes(left.layerName.View(), right.layerName.View());
    if (name != 0) {
        return name;
    }

    if (left.weightmapIndex == right.weightmapIndex) {
        return 0;
    }

    return left.weightmapIndex < right.weightmapIndex ? -1 : 1;
}

} // namespace

Result<void> AddStaticLayerWeight(StringView layerName, uint32 weightmapIndex,
                                  Array<MaterialStaticLayerWeight>& weights) noexcept {
    MaterialStaticLayerWeight weight(weights.GetAllocator());
    weight.weightmapIndex = weightmapIndex;
    if (auto assigned = weight.layerName.TryAssign(layerName); !assigned) {
        return assigned;
    }

    return weights.TryPushBack(Move(weight));
}

Result<void> NormalizeStaticLayerWeights(Array<MaterialStaticLayerWeight>& weights) noexcept {
    Array<MaterialStaticLayerWeight> sorted(weights.GetAllocator());
    if (auto reserved = sorted.TryReserve(weights.Size()); !reserved) {
        return reserved;
    }

    for (const MaterialStaticLayerWeight& source : weights) {
        if (source.layerName.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        MaterialStaticLayerWeight weight(weights.GetAllocator());
        weight.weightmapIndex = source.weightmapIndex;
        if (auto folded = FoldLayerName(source.layerName.View(), weight.layerName); !folded) {
            return folded;
        }

        usize at = sorted.Size();
        while (at > 0 && CompareLayerWeights(weight, sorted[at - 1]) < 0) {
            --at;
        }

        if (at > 0 && CompareLayerWeights(weight, sorted[at - 1]) == 0) {
            continue;
        }

        if (auto inserted = sorted.TryInsert(Move(weight), at); !inserted) {
            return inserted;
        }
    }

    weights = Move(sorted);
    return Result<void>::Success();
}

} // namespace rocks::material
