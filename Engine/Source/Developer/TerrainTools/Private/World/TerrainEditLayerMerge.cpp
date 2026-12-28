// component 하나의 edit layer 병합(Docs/Design/Terrain 5.5절 TN2d2b2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditLayerMerge.h"
#include "TerrainWorldMergeInputs.h"

#include <Core/Result.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

TerrainEditLayerMerge::TerrainEditLayerMerge(const TerrainInfo& info, const TerrainWorldEdit& edit,
                                             const TerrainPatchSet* patches,
                                             const TerrainBrushStageSet* stages) noexcept
    : info_(info), edit_(edit), patchInputs_(patches), brushInputs_(stages) {
}

ErrorCode TerrainEditLayerMerge::Begin(usize component, Span<const usize> layers, bool forceVisible,
                                       TerrainCombinedEnd end) noexcept {
    const TerrainComponentEditData& data = edit_.EditData(component);
    component_ = component;
    layers_ = layers;
    forceVisible_ = forceVisible;
    end_ = end;
    vertexCount_ = data.VertexCount();
    entries_.Clear();
    ids_.Clear();
    patchInputs_.Begin(edit_.ComponentKey(component), vertexCount_);
    brushInputs_.Begin(data.merged.brushStages.View(), vertexCount_);
    if (auto reserved = entries_.TryReserve(layers.Size()); !reserved) {
        return reserved.Error();
    }

    for (const usize layer : layers) {
        const TerrainEditLayerData* entry = nullptr;
        if (const ErrorCode missing = TerrainWorldFindEntry(data, edit_.LayerAt(layer), entry);
            missing != ErrorCode::None) {
            return missing;
        }

        (void)entries_.TryPushBack(entry); // 자리를 확보했다
    }

    return ErrorCode::None;
}

ErrorCode TerrainEditLayerMerge::MergeHeights(Array<uint16>& out) noexcept {
    heightLayers_.Clear();
    for (usize slot = 0; slot < layers_.Size(); ++slot) {
        const TerrainWorldEditLayer& layer = edit_.LayerAt(layers_[slot]);
        if (entries_[slot] == nullptr) {
            if (auto added = patchInputs_.AddHeights(layer.state, heightLayers_); !added) {
                return added.Error();
            }

            continue;
        }

        auto input = TerrainWorldHeightInput(layer, *entries_[slot], vertexCount_, zeroAlpha_);
        if (!input) {
            return input.Error();
        }

        TerrainHeightMergeLayer height = input.Value();
        height.visible = height.visible || forceVisible_;
        if (auto added = heightLayers_.TryPushBack(height); !added) {
            return added.Error();
        }

        if (!AddsBrushes(slot)) {
            continue;
        }

        if (auto added = brushInputs_.AddHeights(layer.state.layerGuid, heightLayers_); !added) {
            return added.Error();
        }
    }

    out.Clear();
    if (auto resized = out.TryResize(vertexCount_); !resized) {
        return resized.Error();
    }

    auto merged = TerrainMerge::MergeHeights(heightLayers_.View(), out.View());
    return merged ? ErrorCode::None : merged.Error();
}

ErrorCode TerrainEditLayerMerge::MergeWeights(TerrainEditLayerMergeOutput output,
                                              TerrainPaintLayerSource& paintLayers) noexcept {
    patched_.Clear();
    for (usize slot = 0; slot < layers_.Size(); ++slot) {
        const TerrainWorldEditLayer& layer = edit_.LayerAt(layers_[slot]);
        if (entries_[slot] == nullptr) {
            if (auto added = patchInputs_.AddPaintLayers(layer, patched_); !added) {
                return added.Error();
            }
        } else if (AddsBrushes(slot)) {
            if (auto added = brushInputs_.AddPaintLayers(layer.state.layerGuid, patched_); !added) {
                return added.Error();
            }
        }
    }

    if (auto ordered = TerrainWorldOrderPaintLayers(info_, entries_.View(), patched_.View(), ids_);
        !ordered) {
        return ordered.Error();
    }

    if (const ErrorCode found = TerrainWorldFindPaintBlends(
            info_.TerrainGuid(), edit_.ComponentKey(component_), paintLayers, ids_.View(), blends_);
        found != ErrorCode::None) {
        return found;
    }

    const usize paintCount = ids_.Size();
    planes_.Clear();
    weightLayers_.Clear();
    weights_.Clear();
    if (auto resized = planes_.TryResize(paintCount * layers_.Size()); !resized) {
        return resized.Error();
    }

    if (auto resized = weights_.TryResize(paintCount * vertexCount_); !resized) {
        return resized.Error();
    }

    for (usize slot = 0; slot < layers_.Size(); ++slot) {
        const TerrainWorldEditLayer& layer = edit_.LayerAt(layers_[slot]);
        if (entries_[slot] == nullptr) {
            if (auto added = patchInputs_.AddWeights(layer, ids_.View(), weightLayers_); !added) {
                return added.Error();
            }

            continue;
        }

        Span<TerrainWeightMergePlane> row(planes_.Data() + slot * paintCount, paintCount);
        TerrainWeightMergeLayer input =
            TerrainWorldWeightInput(layer, *entries_[slot], ids_.View(), row);
        input.visible = input.visible || forceVisible_;
        if (auto added = weightLayers_.TryPushBack(input); !added) {
            return added.Error();
        }

        if (!AddsBrushes(slot)) {
            continue;
        }

        if (auto added = brushInputs_.AddWeights(layer.state.layerGuid, blends_.View(), ids_.View(),
                                                 weightLayers_);
            !added) {
            return added.Error();
        }
    }

    auto* merge = &TerrainMerge::MergeWeights;
    if (output == TerrainEditLayerMergeOutput::Intermediate) {
        merge = &TerrainMerge::MergeIntermediateWeights;
    } else if (output == TerrainEditLayerMergeOutput::Unfinished) {
        merge = &TerrainMerge::MergeUnfinishedWeights;
    }

    auto merged = merge(blends_.View(), weightLayers_.View(), vertexCount_, weights_.View());
    return merged ? ErrorCode::None : merged.Error();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
