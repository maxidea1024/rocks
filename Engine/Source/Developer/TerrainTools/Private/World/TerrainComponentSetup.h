#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

class World;
struct TerrainComponentEditData;

// 등록 전 지형 component에 넣을 크기와 자리다. 크기 셋은 주인과 같아야 등록된다(Docs/Design/Terrain
// 2.7절).
struct TerrainComponentPlacement {
    IntVec2 sectionBase;
    // component를 가질 proxy의 sectionBase다. 상대 위치가 여기서 나온다.
    IntVec2 proxySectionBase;
    int32 componentSizeQuads = 0;
    int32 subsectionSizeQuads = 0;
    int32 numSubsections = 0;

    // 칸 key의 component 자리다. sizing에서는 subsection 크기와 수만 본다.
    static TerrainComponentPlacement Of(const TerrainSizing& sizing, IntVec2 key,
                                        IntVec2 proxySectionBase) noexcept {
        const int32 quads = sizing.ComponentSizeQuads();
        TerrainComponentPlacement placement;
        placement.sectionBase = IntVec2(key.x * quads, key.y * quads);
        placement.proxySectionBase = proxySectionBase;
        placement.componentSizeQuads = quads;
        placement.subsectionSizeQuads = sizing.subsectionSizeQuads;
        placement.numSubsections = sizing.numSubsections;
        return placement;
    }
};

// 등록 전 TerrainComponent에 자리, 크기, 편집 소스를 넣는다. 새 지형(CreateTerrain)과 component
// 더하기(AddTerrainComponents), 격자 바꾸기(ChangeTerrainGridSize)가 함께 쓴다. 오류는
// component 읽기, SetRelativeLocation, SetEditData의 오류다.
Result<void> TerrainSetupComponent(World& world, ObjectHandle component,
                                   const TerrainComponentPlacement& placement,
                                   TerrainComponentEditData&& editData) noexcept;

// 등록 전 충돌 짝에 자리를 넣는다. 충돌 데이터는 첫 병합이 채운다(4.6절). 오류는
// TerrainSetupComponent와 같다.
Result<void> TerrainSetupCollision(World& world, ObjectHandle component, IntVec2 sectionBase,
                                   IntVec2 proxySectionBase) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
