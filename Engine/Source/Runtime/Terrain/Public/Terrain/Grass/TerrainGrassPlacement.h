#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Terrain/Grass/TerrainGrassLayout.h>
#include <Terrain/Grass/TerrainGrassMap.h>
#include <Terrain/Grass/TerrainGrassRules.h>
#include <Terrain/TerrainAllocator.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

namespace rocks {

// 구역 하나에 grass 인스턴스를 놓는 계산이다(Docs/Design/Terrain 6.8.3절 — UE FAsyncGrassBuilder,
// LandscapeGrass.cpp:2110–2670). 입력을 모두 값으로 갖고 World와 에셋을 만지지 않으므로 작업
// 스레드에서 돌린다. 같은 입력은 몇 번을 돌려도 같은 결과다.
//
// 좌표: 결과는 grass 컴포넌트 공간이다. 원점은 지형 component의 (0, 0) 정점(높이 0)이고, 축은
// 지형을 따르며 scale은 1이다(지형 scale은 위치에 곱해 둔다).
//
// 사용 예:
//   TerrainGrassPlacement placement;
//   placement.map = component.GrassMap();
//   placement.grass = TryMakeNameKey("Meadow").Value();
//   placement.rules = TerrainGrassRules::From(variety);
//   placement.terrainScale = Vec3d(100.0, 100.0, 100.0);
//   placement.layout = TerrainGrassLayout::Make(componentSize, density, 65536);
//   placement.seed = TerrainGrassSeed(placement.grass, typeId, componentKey, {}, 0);
//   auto placed = placement.Place();                       // 작업 스레드
//   if (placed) { (void)placed.Value().Prepare(placement.seed, &meshBounds); }
struct ROCKS_TERRAIN_API TerrainGrassPlacement {
    SharedPtr<const TerrainGrassMap> map;
    // 놓을 grass의 이름이다. map에 그 평면이 없으면 결과가 비었다.
    NameKey grass;
    TerrainGrassRules rules;
    Vec3d terrainScale = Vec3d::One();
    TerrainGrassLayout layout;
    // 놓을 구역이다(0 이상 layout.sectionsPerSide 미만).
    IntVec2 section;
    // Halton 배치에서 이 구역의 첫 자리 번호다(rules.useGrid면 쓰지 않는다). 1부터 시작해 앞
    // 구역의 자리 수만큼 나아간다.
    uint32 haltonStart = 1;
    int32 seed = 1;
    // grass 컴포넌트의 world 변환이다. 제외 상자를 볼 때만 쓴다.
    Transform componentToWorld;
    // 이 안(경계 포함)에는 놓지 않는 world 축 상자다.
    Array<Box<double>> exclusionBoxes{TerrainAllocator()};

    // 놓은 인스턴스를 공간 순서(Morton)로 돌려준다. custom data는 없다. 오류: map이 없거나, 구역이
    // 범위 밖이거나, scale이나 placementJitter가 유한하지 않으면 InvalidArgument, 할당 실패는
    // OutOfMemory다.
    Result<InstancedStaticMeshInstances> Place() const noexcept;
};

// 구역의 난수 seed다. 0은 나오지 않는다(인스턴스 컴포넌트에서 0은 "컴포넌트마다 정함"이다). type은
// 재정의까지 푼 grass 종류 에셋의 id, component는 지형 component의 자리(sectionBase ÷ 크기),
// variety는 그 종류 안의 번호다. grass 컴포넌트의 instancingRandomSeed에도 이 값을 넣는다.
ROCKS_TERRAIN_API int32 TerrainGrassSeed(NameKey grass, const AssetId& type,
                                         const IntVec2& component, const IntVec2& section,
                                         int32 variety) noexcept;

} // namespace rocks
