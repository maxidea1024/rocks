// 지형 충돌 데이터 검사(Docs/Design/Terrain 4.6절 1).
#include <Terrain/Components/TerrainCollisionData.h>

#include <Core/Math/MathUtility.h>
#include <World/Physics/HeightfieldData.h>

namespace rocks {

namespace {

usize TerrainCollisionVertexCount(int32 sizeQuads) noexcept {
    const usize side = static_cast<usize>(sizeQuads) + 1;
    return side * side;
}

template <typename T>
bool TerrainCollisionSameArray(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool TerrainCollisionSameVector(const Vec3d& left, const Vec3d& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z;
}

bool TerrainCollisionLayersInRange(const Array<uint8>& layers, usize layerCount) noexcept {
    for (const uint8 layer : layers) {
        if (layer != TerrainCollisionNoDominantLayer && layer >= layerCount) {
            return false;
        }
    }

    return true;
}

bool TerrainCollisionNumbersInRange(const Array<uint8>& numbers, usize materialCount) noexcept {
    for (const uint8 number : numbers) {
        if (number > materialCount) {
            return false;
        }
    }

    return true;
}

} // namespace

usize TerrainCollisionData::ComplexCellCount() const noexcept {
    const usize side = collisionSizeQuads > 0 ? static_cast<usize>(collisionSizeQuads) : 0;
    return side * side;
}

usize TerrainCollisionData::SimpleCellCount() const noexcept {
    const usize side =
        simpleCollisionSizeQuads > 0 ? static_cast<usize>(simpleCollisionSizeQuads) : 0;
    return side * side;
}

Result<void> TerrainCollisionData::Validate() const noexcept {
    const auto invalid = []() noexcept {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };

    // 표본 수(크기 + 1)는 물리 heightfield 상한 안이어야 한다.
    const int32 maxSizeQuads = static_cast<int32>(HeightfieldMaxSampleCount) - 1;
    if (collisionSizeQuads < 1 || collisionSizeQuads > maxSizeQuads ||
        !math::IsFinite(collisionScale) || collisionScale <= 0.0f) {
        return invalid();
    }

    if (simpleCollisionSizeQuads < 0 || simpleCollisionSizeQuads >= collisionSizeQuads) {
        return invalid();
    }

    // 상자는 유한하고 축마다 min <= max다(같음 비교가 == 비교라 NaN을 들이지 않는다).
    if (!cachedLocalBox.IsValid()) {
        return invalid();
    }

    const bool hasSimple = simpleCollisionSizeQuads > 0;
    const usize vertices = TerrainCollisionVertexCount(collisionSizeQuads);
    const usize simpleVertices =
        hasSimple ? TerrainCollisionVertexCount(simpleCollisionSizeQuads) : 0;
    if (heights.Size() != vertices || simpleHeights.Size() != simpleVertices) {
        return invalid();
    }

    if (componentLayerInfos.Size() > TerrainCollisionMaxLayerInfos) {
        return invalid();
    }

    for (const AssetId& layerInfo : componentLayerInfos) {
        if (layerInfo.IsNull()) {
            return invalid();
        }
    }

    // 우세 layer가 비면 칠 layer가 없다(UE는 후보가 없을 때 둘을 함께 비운다).
    if (dominantLayers.IsEmpty()) {
        if (!componentLayerInfos.IsEmpty() || !simpleDominantLayers.IsEmpty()) {
            return invalid();
        }
    } else if (dominantLayers.Size() != vertices || simpleDominantLayers.Size() != simpleVertices) {
        return invalid();
    }

    if (!TerrainCollisionLayersInRange(dominantLayers, componentLayerInfos.Size()) ||
        !TerrainCollisionLayersInRange(simpleDominantLayers, componentLayerInfos.Size())) {
        return invalid();
    }

    // 머티리얼이 정한 번호는 목록과 함께 있다.
    const bool hasOutputs = !outputMaterials.IsEmpty();
    if (outputMaterials.Size() > TerrainCollisionMaxOutputMaterials ||
        outputNumbers.Size() != (hasOutputs ? vertices : 0) ||
        simpleOutputNumbers.Size() != (hasOutputs ? simpleVertices : 0) ||
        !TerrainCollisionNumbersInRange(outputNumbers, outputMaterials.Size()) ||
        !TerrainCollisionNumbersInRange(simpleOutputNumbers, outputMaterials.Size())) {
        return invalid();
    }

    if (cellMaterials.Size() != ComplexCellCount() + SimpleCellCount() ||
        materials.Size() > TerrainCollisionMaxMaterials) {
        return invalid();
    }

    for (const uint8 material : cellMaterials) {
        if (material != HeightfieldHoleMaterial && material >= materials.Size()) {
            return invalid();
        }
    }

    for (const BodyMaterial& material : materials) {
        if (!IsValidBodyMaterial(material)) {
            return invalid();
        }
    }

    return Result<void>::Success();
}

bool TerrainCollisionData::SameAs(const TerrainCollisionData& other) const noexcept {
    return collisionSizeQuads == other.collisionSizeQuads &&
           collisionScale == other.collisionScale &&
           simpleCollisionSizeQuads == other.simpleCollisionSizeQuads &&
           TerrainCollisionSameVector(cachedLocalBox.min, other.cachedLocalBox.min) &&
           TerrainCollisionSameVector(cachedLocalBox.max, other.cachedLocalBox.max) &&
           TerrainCollisionSameArray(heights, other.heights) &&
           TerrainCollisionSameArray(componentLayerInfos, other.componentLayerInfos) &&
           TerrainCollisionSameArray(dominantLayers, other.dominantLayers) &&
           TerrainCollisionSameArray(simpleHeights, other.simpleHeights) &&
           TerrainCollisionSameArray(simpleDominantLayers, other.simpleDominantLayers) &&
           TerrainCollisionSameArray(outputMaterials, other.outputMaterials) &&
           TerrainCollisionSameArray(outputNumbers, other.outputNumbers) &&
           TerrainCollisionSameArray(simpleOutputNumbers, other.simpleOutputNumbers) &&
           mapHash == other.mapHash &&
           TerrainCollisionSameArray(cellMaterials, other.cellMaterials) &&
           TerrainCollisionSameArray(materials, other.materials);
}

} // namespace rocks
