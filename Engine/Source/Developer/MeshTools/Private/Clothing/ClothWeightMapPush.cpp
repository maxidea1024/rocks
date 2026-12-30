#include <MeshTools/Clothing/ClothWeightMapPush.h>

#include <Base/TypeTraits.h>

namespace rocks {

namespace {

// 대상 열거의 값 범위다(uint8 — None 0은 넣지 않는다).
constexpr uint32 ClothWeightTargetValueCount = 256;
static_assert(IsSameV<UnderlyingTypeT<ClothWeightTarget>, uint8>,
              "ClothWeightTargetValueCount assumes a uint8 ClothWeightTarget");

} // namespace

Result<void> PushClothWeightMaps(Span<const ClothWeightMap> painted, uint32 vertexCount,
                                 Array<ClothTargetWeights>& out) noexcept {
    out.Clear();
    for (const ClothWeightMap& map : painted) {
        if (map.enabled && map.target != ClothWeightTarget::None &&
            map.values.Size() != vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 대상 값 오름차순으로, 그 대상의 마지막 켜진 map을 넣는다(UE FindOrAddWeightMap 덮어쓰기).
    for (uint32 value = 1; value < ClothWeightTargetValueCount; ++value) {
        const ClothWeightTarget target = static_cast<ClothWeightTarget>(value);
        const ClothWeightMap* chosen = nullptr;
        for (const ClothWeightMap& map : painted) {
            if (map.enabled && map.target == target) {
                chosen = &map;
            }
        }

        if (chosen == nullptr) {
            continue;
        }

        ClothTargetWeights weights(out.GetAllocator());
        weights.target = target;
        if (auto copied = weights.values.TryAppend(chosen->values.View()); !copied) {
            return copied;
        }

        if (auto pushed = out.TryPushBack(Move(weights)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

const ClothTargetWeights* FindClothWeightMap(Span<const ClothTargetWeights> maps,
                                             ClothWeightTarget target) noexcept {
    for (const ClothTargetWeights& map : maps) {
        if (map.target == target) {
            return &map;
        }
    }

    return nullptr;
}

} // namespace rocks
