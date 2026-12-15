#pragma once

#include <Base/Guid.h>
#include <TerrainTools/Merge/TerrainHeightBlendMode.h>

namespace rocks {

// TerrainEditData 묶음의 edit layer 하나의 상태다(Docs/Design/Terrain 5.2절·5.5절 TN1e 세부). TN2가
// TerrainEditLayer 객체에서 채운다. 묶음 안 순서는 아래가 0번이다(Terrain::editLayers 순서).
//
// - layerGuid: component 편집 원천의 layer 데이터(TerrainEditLayerData::layerGuid)와 잇는 값.
// - heightBlendMode·heightAlpha·visible: 합성 읽기(ReadCombinedHeights)의 높이 병합 입력(5.3절 2).
// - locked·supportsEditingTools: 쓰기 허용(잠겼거나 도구로 못 고치는 layer에 쓰면 InvalidArgument).
//
// 사용 예: TerrainEditLayerState state; state.layerGuid = standardLayerGuid;
struct TerrainEditLayerState {
    Guid layerGuid;
    TerrainHeightBlendMode heightBlendMode = TerrainHeightBlendMode::Additive;
    float heightAlpha = 1.0f;
    bool visible = true;
    bool locked = false;
    bool supportsEditingTools = true;
};

} // namespace rocks
