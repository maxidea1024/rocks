#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Patch/TerrainPatchInputs.h"
#include "../ScriptBrush/TerrainBrushStageInputs.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainCombinedEnd.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>

namespace rocks {

class TerrainBrushStageSet;
class TerrainInfo;
class TerrainPaintLayerSource;
class TerrainPatchSet;
class TerrainWorldEdit;
struct TerrainEditLayerData;

// 병합 weight를 쓰는 방식이다.
enum class TerrainEditLayerMergeOutput : uint8 {
    // MergeWeights다(Collapse All — 병합 처리와 같은 8 bit).
    Final,
    // MergeUnfinishedWeights다(패치에 담을 땅 — 위에 더 섞일 값).
    Unfinished,
    // MergeIntermediateWeights다(Collapse — UE 선택 렌더 읽기의 내림 8 bit).
    Intermediate,
};

// component 하나의 edit layer 몇을 병합한다(Docs/Design/Terrain 5.5절 TN2d2b2, 15.9절). Collapse,
// Collapse All, 패치에 담을 땅 읽기가 함께 쓴다. 평면은 여기가 들고 Begin이 다시 쓴다.
//
// 모든 함수는 처음 오류를 돌려준다. 칠 layer의 섞기 값이 없는 것은 Error 로그를 남겼고, 나머지는
// 부르는 쪽이 알린다. patches는 합치는 layer에 보이는 패치 layer가 없으면 null이어도 된다. stages가
// null이면 스크립트 brush의 결과를 넣지 않는다.
//
// 사용 예:
//   TerrainEditLayerMerge merge(info, edit, patches, stages);
//   if (merge.Begin(component, layers, false) != ErrorCode::None) { ... }
//   Array<uint16> heights(TerrainAllocator());
//   if (merge.MergeHeights(heights) != ErrorCode::None) { ... }
class TerrainEditLayerMerge {
public:
    // info와 edit와 patches와 stages는 이 객체보다 오래 살아야 한다.
    TerrainEditLayerMerge(const TerrainInfo& info, const TerrainWorldEdit& edit,
                          const TerrainPatchSet* patches,
                          const TerrainBrushStageSet* stages) noexcept;
    TerrainEditLayerMerge(const TerrainEditLayerMerge&) = delete;
    TerrainEditLayerMerge& operator=(const TerrainEditLayerMerge&) = delete;

    // edit의 component번 component와 섞을 layer들(edit의 layer 번호, 아래부터)을 정한다.
    // forceVisible이면 모두 보이게 켠다(Collapse — UE enable override). end는 마지막 layer의
    // 스크립트 brush까지 넣는지다. layers는 다음 Begin까지 살아야 한다.
    ErrorCode Begin(usize component, Span<const usize> layers, bool forceVisible,
                    TerrainCombinedEnd end = TerrainCombinedEnd::LayerResult) noexcept;

    // 합친 높이를 out에 쓴다(정점 수로 늘린다).
    ErrorCode MergeHeights(Array<uint16>& out) noexcept;

    // 합친 weight를 PaintLayers와 Weights에 둔다.
    ErrorCode MergeWeights(TerrainEditLayerMergeOutput output,
                           TerrainPaintLayerSource& paintLayers) noexcept;

    // 합친 칠 layer다(지형의 칠 layer 순서). MergeWeights가 정한다.
    Span<const AssetId> PaintLayers() const noexcept {
        return ids_.View();
    }

    // Begin 뒤의 병합이 낡았거나 아직 없는 brush의 결과를 만났는지다.
    bool UsedStaleBrushes() const noexcept {
        return brushInputs_.UsedStale();
    }

    // PaintLayers의 paint번 평면이다.
    Span<const uint8> Weights(usize paint) const noexcept {
        return Span<const uint8>(weights_.Data() + paint * vertexCount_, vertexCount_);
    }

private:
    // slot번 layer 뒤에 그 layer의 brush를 넣는지다.
    bool AddsBrushes(usize slot) const noexcept {
        return slot + 1 < layers_.Size() || end_ == TerrainCombinedEnd::LayerResult;
    }

    const TerrainInfo& info_;
    const TerrainWorldEdit& edit_;
    TerrainPatchInputs patchInputs_;
    TerrainBrushStageInputs brushInputs_;
    Span<const usize> layers_;
    usize component_ = 0;
    usize vertexCount_ = 0;
    bool forceVisible_ = false;
    TerrainCombinedEnd end_ = TerrainCombinedEnd::LayerResult;
    // layers_ 순서다. null은 데이터를 저장하지 않는 layer다.
    Array<const TerrainEditLayerData*> entries_{TerrainAllocator()};
    Array<TerrainHeightMergeLayer> heightLayers_{TerrainAllocator()};
    Array<uint16> zeroAlpha_{TerrainAllocator()};
    // 패치와 brush가 바꾸는 칠 layer다.
    Array<AssetId> patched_{TerrainAllocator()};
    Array<AssetId> ids_{TerrainAllocator()};
    Array<TerrainPaintLayerBlend> blends_{TerrainAllocator()};
    Array<TerrainWeightMergePlane> planes_{TerrainAllocator()};
    Array<TerrainWeightMergeLayer> weightLayers_{TerrainAllocator()};
    Array<uint8> weights_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
