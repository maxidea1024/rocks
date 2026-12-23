// Erosion이 쓰는 무름(Docs/Design/Terrain 8.9.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainLayerSoftness.h"

#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainEditData.h>
#include <TerrainTools/World/TerrainLayerHardnessSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

namespace {

constexpr float SoftnessMaxWeight = 255.0f;

Result<void> SoftnessNote(const AssetId& layer, Array<AssetId>& layers) noexcept {
    for (const AssetId& known : layers) {
        if (known == layer) {
            return Result<void>::Success();
        }
    }

    return layers.TryPushBack(layer);
}

// 빌린 component들에 칠이 있는 layer를 모은다.
Result<void> SoftnessLayers(const TerrainWorldEdit& edit, const Guid& layerGuid, bool isMerged,
                            Array<AssetId>& layers) noexcept {
    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        const TerrainComponentEditData& data = edit.EditData(index);
        if (isMerged) {
            for (const TerrainMergedWeights& weights : data.merged.weights) {
                if (auto noted = SoftnessNote(weights.layerInfo, layers); !noted) {
                    return noted;
                }
            }

            continue;
        }

        const TerrainEditLayerData* layer = data.FindLayer(layerGuid);
        if (layer == nullptr) {
            continue;
        }

        for (const TerrainEditLayerWeights& weights : layer->weights) {
            if (auto noted = SoftnessNote(weights.layerInfo, layers); !noted) {
                return noted;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadTerrainLayerSoftness(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                      bool isMerged, const IntRect& rect,
                                      TerrainLayerHardnessSource& hardness,
                                      Array<float>& out) noexcept {
    const usize count =
        static_cast<usize>(rect.max.x - rect.min.x) * static_cast<usize>(rect.max.y - rect.min.y);
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    for (float& softness : out) {
        softness = 1.0f;
    }

    Array<AssetId> layers(TerrainAllocator());
    if (auto collected = SoftnessLayers(edit, layerGuid, isMerged, layers); !collected) {
        return collected;
    }

    const TerrainVertexRect vertices{rect.min, IntVec2(rect.max.x - 1, rect.max.y - 1)};
    Array<uint8> weights(TerrainAllocator());
    for (const AssetId& layer : layers) {
        // 어느 component에도 없는 정점은 읽기가 바꾸지 않는다.
        weights.Clear();
        if (auto resized = weights.TryResize(count); !resized) {
            return resized;
        }

        auto read = isMerged ? edit.Data().ReadMergedWeights(layer, vertices, weights.View())
                             : edit.Data().ReadWeights(layerGuid, layer, vertices, weights.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // 붓 아래에 없는 layer는 묻지 않는다. 그 layer info를 읽지 못해도 침식할 수 있다.
        bool isPainted = false;
        for (const uint8 weight : weights) {
            isPainted = isPainted || weight != 0;
        }

        if (!isPainted) {
            continue;
        }

        auto found = hardness.FindHardness(layer);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        for (usize index = 0; index < count; ++index) {
            out[index] -= static_cast<float>(weights[index]) / SoftnessMaxWeight * found.Value();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
