// grass map의 생성 키(Docs/Design/Terrain 6.8.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

// 자리 해시의 식을 고치면 올린다.
constexpr uint32 GrassMapPlacementVersion = 1;

// 해시에 한 번에 넣는 높이 수다.
constexpr usize GrassKeyBlock = 256;

void HashGrassKeyValue(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(uint64)];
    for (usize index = 0; index < sizeof(bytes); ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

void HashGrassKeyHeights(ContentHasher& hasher, Span<const uint16> heights) noexcept {
    uint8 bytes[GrassKeyBlock * sizeof(uint16)];
    for (usize start = 0; start < heights.Size(); start += GrassKeyBlock) {
        const usize count = math::Min(GrassKeyBlock, heights.Size() - start);
        for (usize index = 0; index < count; ++index) {
            const uint16 height = heights[start + index];
            bytes[index * 2] = static_cast<uint8>(height);
            bytes[index * 2 + 1] = static_cast<uint8>(height >> 8);
        }

        hasher.Update(Span<const uint8>(bytes, count * sizeof(uint16)));
    }
}

bool HasGrassKeyWeight(Span<const uint8> weights) noexcept {
    for (const uint8 weight : weights) {
        if (weight != 0) {
            return true;
        }
    }

    return false;
}

// q와 −q는 같은 회전이다. 0이 아닌 첫 값이 양수가 되게 하는 부호다.
double GrassKeyRotationSign(const Quatd& rotation) noexcept {
    const double parts[] = {rotation.w, rotation.x, rotation.y, rotation.z};
    for (const double part : parts) {
        if (part != 0.0) {
            return part < 0.0 ? -1.0 : 1.0;
        }
    }

    return 1.0;
}

} // namespace

Result<ContentHash> TerrainGrassMapKey(const TerrainGrassMapKeyInput& input) noexcept {
    using KeyResult = Result<ContentHash>;
    const TerrainComponentEditData& data = input.data;
    const usize vertices = data.VertexCount();
    if (!TerrainSizing::IsValidComponentSizeQuads(data.componentSizeQuads) ||
        data.merged.heights.Size() != vertices || data.merged.normalX.Size() != vertices ||
        data.merged.normalY.Size() != vertices) {
        return KeyResult::Failure(ErrorCode::InvalidArgument);
    }

    for (const TerrainMergedWeights& weights : data.merged.weights) {
        if (weights.weights.Size() != vertices) {
            return KeyResult::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 배열의 순서는 병합 이력을 따르므로 id 순서로 넣는다.
    Array<const TerrainMergedWeights*> layers(TerrainAllocator());
    for (const TerrainMergedWeights& weights : data.merged.weights) {
        if (!HasGrassKeyWeight(weights.weights.View())) {
            continue;
        }

        if (auto added = layers.TryPushBack(&weights); !added) {
            return KeyResult::Failure(added.Error());
        }
    }

    algo::Sort(layers.View(),
               [](const TerrainMergedWeights* left, const TerrainMergedWeights* right) noexcept {
                   return GuidLess(left->layerInfo.value, right->layerInfo.value);
               });

    ContentHasher hasher;
    HashGrassKeyValue(hasher, TerrainGrassMapKeyVersion);
    HashGrassKeyValue(hasher, TerrainGrassMapFormat::Version);
    HashGrassKeyValue(hasher, static_cast<uint64>(data.componentSizeQuads));
    hasher.Update(Span<const uint8>(input.material.bytes));
    HashGrassKeyValue(hasher, input.bakesHeight ? 1 : 0);
    HashGrassKeyHeights(hasher, data.merged.heights.View());
    hasher.Update(data.merged.normalX.View());
    hasher.Update(data.merged.normalY.View());
    HashGrassKeyValue(hasher, layers.Size());
    for (const TerrainMergedWeights* weights : layers) {
        HashGrassKeyValue(hasher, weights->layerInfo.value.high);
        HashGrassKeyValue(hasher, weights->layerInfo.value.low);
        hasher.Update(weights->weights.View());
    }

    return KeyResult::Success(hasher.Finish());
}

ContentHash TerrainGrassMapPlacementKey(const Transform& placement) noexcept {
    const double sign = GrassKeyRotationSign(placement.rotation);
    const double parts[] = {
        placement.rotation.x * sign, placement.rotation.y * sign, placement.rotation.z * sign,
        placement.rotation.w * sign, placement.translation.x,     placement.translation.y,
        placement.translation.z,     placement.scale.x,           placement.scale.y,
        placement.scale.z,
    };
    ContentHasher hasher;
    HashGrassKeyValue(hasher, GrassMapPlacementVersion);
    for (const double part : parts) {
        // −0과 0은 같은 변환이다.
        HashGrassKeyValue(hasher, part == 0.0 ? 0 : platform::BitCast<uint64>(part));
    }

    return hasher.Finish();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
