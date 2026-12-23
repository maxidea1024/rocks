#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/Layers/TerrainTargetLayerOrder.h>

namespace rocks {

// 지형 하나의 주인 Actor다(Docs/Design/Terrain 2.2절 — UE ALandscape). 공유 속성의 원본이고 edit
// layer 목록을 갖는다. 작은 지형은 component를 직접 갖고, 큰 지형은 격자 칸 TerrainRegion이 나눠
// 갖는다.
//
// 사용 예:
//   auto terrain = world.SpawnActor<Terrain>();
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_TERRAIN_API Terrain : public TerrainProxy {
    ROCKS_GENERATED_BODY()

public:
    explicit Terrain(Allocator& allocator) noexcept;
    ~Terrain() noexcept override;

    Terrain* AsTerrain() noexcept override {
        return this;
    }

    // 공유 속성의 원본이라 늘 읽는다. 셀로 나뉘어 읽히는 것은 TerrainRegion이다(UE ALandscape의
    // CanChangeIsSpatiallyLoadedFlag — Docs/Design/WorldStreaming 2.3절).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    // edit layer 하위 객체 목록이다(UE LandscapeEditLayers — 아래가 0번, 에디터 전용, 5.2절).
    // 조작은 TerrainTools TerrainEditLayerOps(TN2d)가 EditObjects로 한다.
    ROCKS_PROPERTY(EditorOnly)
    ObjectRefArray<TerrainEditLayer> editLayers;

    // 편집기가 칠 layer 목록을 보이는 차례다(8.10.5절 — UE TargetLayerDisplayOrder와
    // TargetLayerDisplayOrderList). 조작은 TerrainTools SetTerrainTargetLayerOrdering이 한다.
    ROCKS_PROPERTY(EditorOnly)
    TerrainTargetLayerOrder targetLayerOrder = TerrainTargetLayerOrder::Default;

    // 거꾸로 보인다. Custom에서는 듣지 않는다.
    ROCKS_PROPERTY(EditorOnly)
    bool isTargetLayerOrderDescending = false;

    // Custom 차례의 이름들이다. targetLayers에 없는 이름은 건너뛰고, 여기 없는 layer는 뒤에 보인다.
    ROCKS_PROPERTY(EditorOnly)
    Array<Name> targetLayerCustomOrder;
#endif
};

} // namespace rocks
