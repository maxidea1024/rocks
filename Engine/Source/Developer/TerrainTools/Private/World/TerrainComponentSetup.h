#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct TerrainComponentEditData;

// 등록 전 지형 component에 넣을 크기와 자리다. 크기 셋은 주인과 같아야 등록된다(Docs/Design/Terrain
// 2.7절).
struct TerrainComponentPlacement {
    IntVec2 sectionBase;
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;
};

// 등록 전 TerrainComponent에 자리, 크기, 편집 소스를 넣는다. 새 지형(CreateTerrain)과 component
// 더하기(AddTerrainComponents)가 함께 쓴다. 소속은 원점(sectionBase 0)의 주인 Actor다. 오류는
// component 읽기, SetRelativeLocation, SetEditData의 오류다.
Result<void> TerrainSetupComponent(World& world, ObjectHandle component,
                                   const TerrainComponentPlacement& placement,
                                   TerrainComponentEditData&& editData) noexcept;

// 등록 전 충돌 짝에 자리를 넣는다. 충돌 데이터는 첫 병합이 채운다(4.6절). 오류는
// TerrainSetupComponent와 같다.
Result<void> TerrainSetupCollision(World& world, ObjectHandle component,
                                   IntVec2 sectionBase) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
