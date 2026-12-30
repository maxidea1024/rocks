#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Edit/TerrainComponentEditData.h>

namespace rocks {

// TerrainEditData 묶음의 component 하나다(Docs/Design/Terrain 5.5절 TN1e 세부). World 없는 값이라
// TN2가 TerrainComponent의 sectionBase와 편집 원천으로 채운다.
//
// - sectionBase: component 첫 정점의 지형 정점 좌표(UE SectionBase). component 크기의 배수다.
// - data: component 편집 원천. TerrainEditData가 사는 동안 빌린다(소유하지 않는다).
// - handle: 그 TerrainComponent handle(TerrainWorldEdit::Open이 채운다 — 5.7절 TN2d4, 에디터
//   sink가 기록을 component에 잇는다). World 없는 묶음(commandlet·시험)은 null이다.
//
// 사용 예: TerrainEditComponent component{IntVec2(63, 0), &editData, componentHandle};
struct TerrainEditComponent {
    IntVec2 sectionBase;
    TerrainComponentEditData* data = nullptr;
    ObjectHandle handle{};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
