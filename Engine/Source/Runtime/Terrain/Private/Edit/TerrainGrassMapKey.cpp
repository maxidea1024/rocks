// grass map의 생성 키(Docs/Design/Terrain 6.8.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Terrain/Edit/TerrainGrassMapKey.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <Terrain/Layers/TerrainHoleWeight.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

// 키 식을 고치면 올린다. 저장한 grass map이 모두 낡은 것이 된다.
constexpr uint32 GrassMapKeyVersion = 1;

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

const TerrainMergedWeights* FindGrassKeyLayer(const TerrainMergedData& merged,
                                              const AssetId& layer) noexcept {
    for (const TerrainMergedWeights& weights : merged.weights) {
        if (weights.layerInfo == layer) {
            return &weights;
        }
    }

    return nullptr;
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

// 구멍인 칸의 번호를 차례로 넣는다. 구멍 layer가 없는 것과 구멍인 칸이 없는 것은 같다.
void HashGrassKeyHoles(ContentHasher& hasher, const TerrainMergedData& merged,
                       int32 quads) noexcept {
    const TerrainMergedWeights* holes = FindGrassKeyLayer(merged, EngineTerrainHoleLayerId);
    if (holes == nullptr) {
        return;
    }

    const usize side = static_cast<usize>(quads);
    for (usize y = 0; y < side; ++y) {
        for (usize x = 0; x < side; ++x) {
            if (holes->weights[y * (side + 1) + x] > TerrainHoleWeightThreshold) {
                HashGrassKeyValue(hasher, y * side + x);
            }
        }
    }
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

    Array<Guid> layers(TerrainAllocator());
    if (auto reserved = layers.TryReserve(input.materialLayers.Size()); !reserved) {
        return KeyResult::Failure(reserved.Error());
    }

    for (const AssetId& layer : input.materialLayers) {
        (void)layers.TryPushBack(layer.value);
    }

    algo::Sort(layers.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });

    ContentHasher hasher;
    HashGrassKeyValue(hasher, GrassMapKeyVersion);
    HashGrassKeyValue(hasher, TerrainGrassMapFormat::Version);
    HashGrassKeyValue(hasher, static_cast<uint64>(data.componentSizeQuads));
    hasher.Update(Span<const uint8>(input.material.bytes));
    HashGrassKeyHeights(hasher, data.merged.heights.View());
    HashGrassKeyValue(hasher, input.readsNormals ? 1 : 0);
    if (input.readsNormals) {
        hasher.Update(data.merged.normalX.View());
        hasher.Update(data.merged.normalY.View());
    }

    // 묶음마다 앞에 수를 넣지 않고 끝에 마커를 둔다: 0인 layer를 세지 않으려면 끝에서야 수를
    // 안다. layer는 16 byte GUID 값과 정해진 길이의 평면이라 마커와 섞이지 않는다.
    uint64 layerCount = 0;
    Guid previous;
    for (const Guid& layer : layers) {
        if (layer == previous) {
            continue;
        }

        previous = layer;
        const TerrainMergedWeights* weights = FindGrassKeyLayer(data.merged, AssetId{layer});
        if (weights == nullptr || !HasGrassKeyWeight(weights->weights.View())) {
            continue;
        }

        HashGrassKeyValue(hasher, layer.high);
        HashGrassKeyValue(hasher, layer.low);
        hasher.Update(weights->weights.View());
        ++layerCount;
    }

    HashGrassKeyValue(hasher, layerCount);
    HashGrassKeyHoles(hasher, data.merged, data.componentSizeQuads);
    HashGrassKeyValue(hasher, NumericLimits<uint64>::Max());
    if (input.placement != nullptr) {
        const Transform& placement = *input.placement;
        const double sign = GrassKeyRotationSign(placement.rotation);
        const double parts[] = {
            placement.rotation.x * sign, placement.rotation.y * sign, placement.rotation.z * sign,
            placement.rotation.w * sign, placement.translation.x,     placement.translation.y,
            placement.translation.z,     placement.scale.x,           placement.scale.y,
            placement.scale.z,
        };
        for (const double part : parts) {
            // −0과 0은 같은 변환이다.
            HashGrassKeyValue(hasher, part == 0.0 ? 0 : platform::BitCast<uint64>(part));
        }
    }

    return KeyResult::Success(hasher.Finish());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
