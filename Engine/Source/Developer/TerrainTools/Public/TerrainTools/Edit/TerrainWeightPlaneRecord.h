#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct TerrainEditLayerWeights;

// 칠 layer 조작이 component 하나의 weight 평면을 통째로 옮기거나 빼기 전에 sink에 넘기는
// 기록이다(Docs/Design/Terrain 8.10.4절). 옮기기는 평면의 주인(layer info)만 바뀌므로 값을 담지
// 않는다. 그래서 큰 지형에서도 undo 기록이 작다.
//
// - component, layerGuid: 그 TerrainComponent와 edit layer.
// - planeIndex: 바꾸기 전 그 평면의 weights 목록 자리.
// - layerInfo: 바꾸기 전의 layer info(null이 아니다).
// - replacement: 바꾼 뒤의 layer info. null이면 평면을 뺀다.
// - removed: 뺄 때만 — 빼기 전 평면(weight와 alpha). 옮길 때는 null이다.
//
// 수명: removed는 RecordWeightPlane 호출 동안만 유효하다. 남기려면 sink가 복사한다.
struct TerrainWeightPlaneRecord {
    ObjectHandle component{};
    Guid layerGuid;
    usize planeIndex = 0;
    AssetId layerInfo;
    AssetId replacement;
    const TerrainEditLayerWeights* removed = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
