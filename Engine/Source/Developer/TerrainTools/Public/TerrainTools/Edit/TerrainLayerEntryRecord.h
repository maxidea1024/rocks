#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Edit/TerrainLayerEntryChange.h>

namespace rocks {

struct TerrainEditLayerData;

// edit layer 조작이 component 편집 원천의 layer 항목을 넣거나 빼기 전에 sink에 넘기는 기록이다
// (Docs/Design/Terrain 5.5절 TN2d2 — Create·Delete·Collapse). 에디터 sink는 이것으로 Transaction에
// 멱등 되돌림 단계를 만든다(5.7절).
//
// - component: 그 TerrainComponent handle.
// - layerGuid·change: 넣는(Added)·빼는(Removed) 항목.
// - position: 그 항목의 layers 자리(Added는 넣을 자리, Removed는 빼기 전 자리 — 되돌릴 때 같은
//   자리에 넣는다).
// - removed: Removed일 때 빼기 전 항목 전체(Added는 null).
// - added: Added일 때 넣는 항목 전체(Clear·Collapse의 바꿔 넣기 — 개정 46). null이면 중립 항목
//   (높이 32768·평면 없음 — Create)이다. redo는 이 내용(null이면 중립)을 넣는다. Removed는 null.
//
// 수명: removed·added는 RecordLayerEntry 호출 동안만 유효하다. 남기려면 sink가
// TerrainEditLayerData::TryClone으로 복사한다.
struct TerrainLayerEntryRecord {
    ObjectHandle component{};
    Guid layerGuid;
    TerrainLayerEntryChange change = TerrainLayerEntryChange::Added;
    usize position = 0;
    const TerrainEditLayerData* removed = nullptr;
    const TerrainEditLayerData* added = nullptr;
};

} // namespace rocks
