#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Merge/TerrainHeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergeLayer.h>
#include <TerrainTools/Merge/TerrainWeightMergePlane.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageUse.h>

namespace rocks {

class TerrainBrushStageSet;

// 스크립트 brush의 저장된 결과를 병합 입력으로 편다(Docs/Design/Terrain 18.5절). World 병합,
// Collapse All, 합성 읽기가 함께 써서 같은 결과를 낸다. 단의 입력이 결과를 만든 때와 같으면 저장된
// 값을, 다르면 임시 값을 넣는다. 평면은 여기가 들고 component가 바뀌면 다시 쓴다.
//
// edit layer의 데이터를 병합 입력에 더한 바로 뒤에 그 layer로 부른다. 단이 없는 layer면 아무것도
// 하지 않는다. 실패는 TerrainMerge의 오류와 할당 오류다.
//
// 사용 예:
//   TerrainBrushStageInputs brushes(stages);
//   brushes.Begin(data.merged.brushStages.View(), vertexCount);
//   for (layer : layers) {
//       (void)heightLayers.TryPushBack(MakeInput(layer));
//       (void)brushes.AddHeights(layer.guid, heightLayers);
//   }
//   (void)TerrainMerge::MergeHeights(heightLayers.View(), merged.View());
class ROCKS_TERRAINTOOLS_API TerrainBrushStageInputs {
public:
    // stages가 null이면 단이 없는 것으로 본다. 이 객체보다 오래 살아야 한다.
    explicit TerrainBrushStageInputs(const TerrainBrushStageSet* stages) noexcept
        : stages_(stages) {
    }

    // component 하나를 시작한다. rows는 다음 Begin까지 바뀌지 않아야 한다. 앞에서 더한 입력은 더
    // 쓰면 안 된다.
    void Begin(Span<const TerrainBrushStageData> rows, usize vertexCount) noexcept;

    // layers(layer의 데이터까지)를 병합한 것이 단의 입력이다. 결과가 있으면 layers를 결과 하나로
    // 바꾼다.
    Result<void> AddHeights(const Guid& layer, Array<TerrainHeightMergeLayer>& layers) noexcept;

    // 결과가 있는 칠 layer를 out에 더한다(이미 있으면 그대로다).
    Result<void> AddPaintLayers(const Guid& layer, Array<AssetId>& out) noexcept;

    // 결과를 Replace로 바꾸는 입력을 layers에 더한다. 평면은 ids 순서이고 바꾸지 않는 칠 layer는
    // Excluded다. blends는 ids의 섞기 값이다. ids에 AddPaintLayers가 준 것이 빠졌으면
    // InvalidArgument다.
    Result<void> AddWeights(const Guid& layer, Span<const TerrainPaintLayerBlend> blends,
                            Span<const AssetId> ids,
                            Array<TerrainWeightMergeLayer>& layers) noexcept;

    // Begin 뒤에 AddHeights와 AddWeights가 지난 단이다. TerrainBrushStageSet::UpdateRows에 준다.
    Span<const TerrainBrushStageUse> HeightUses() const noexcept {
        return heightUses_.View();
    }

    Span<const TerrainBrushStageUse> WeightUses() const noexcept {
        return weightUses_.View();
    }

    // 지난 단에 낡았거나 결과가 없는 것이 있는지다.
    bool UsedStale() const noexcept;

private:
    const TerrainBrushStageData* FindRow(const Guid& layer) const noexcept;

    const TerrainBrushStageSet* stages_ = nullptr;
    Span<const TerrainBrushStageData> rows_;
    usize vertexCount_ = 0;
    // 단의 입력을 만드는 자리다.
    Array<uint16> heightInput_{TerrainAllocator()};
    Array<uint8> weightInputs_{TerrainAllocator()};
    // 평면마다 배열 하나다. 바깥 배열이 자라도 평면의 자리는 그대로다.
    Array<Array<uint16>> heightPlanes_{TerrainAllocator()};
    Array<Array<uint8>> weightPlanes_{TerrainAllocator()};
    Array<Array<TerrainWeightMergePlane>> lines_{TerrainAllocator()};
    Array<TerrainBrushStageUse> heightUses_{TerrainAllocator()};
    Array<TerrainBrushStageUse> weightUses_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
