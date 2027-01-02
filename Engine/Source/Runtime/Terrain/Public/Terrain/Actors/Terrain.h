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

    // 이 지형(region 포함)의 grass를 켜고 끈다(Docs/Design/Terrain 6.6절 — UE
    // ALandscape::SetGrassEnabled). 끄면 있는 grass도 다음 Tick에 사라진다. 저장하지 않는다. 예:
    //   (void)world.With<Terrain>(owner, [](Terrain& terrain) noexcept {
    //       terrain.SetGrassEnabled(false);
    //   });
    void SetGrassEnabled(bool enabled) noexcept {
        grassEnabled_ = enabled;
    }

    bool IsGrassEnabled() const noexcept {
        return grassEnabled_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 복제하면 이 지형을 주인으로 가리키는 region도 모두 함께 복제한다(Docs/Design/Terrain 19.5절).
    // terrainGuid가 같아도 다른 주인을 가리키는 region은 더하지 않는다.
    Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept override;
    // patch와 brush가 이 지형과 함께 edit layer의 GUID를 저장한다.
    bool RenewsDuplicateIds() const noexcept override {
        return true;
    }

    // TerrainProxy의 것에 더해 edit layer의 GUID를 새로 짓는다.
    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override;

    // edit layer 하위 객체 목록이다(UE LandscapeEditLayers — 아래가 0번, 에디터 전용, 5.2절).
    // 조작은 TerrainTools TerrainEditLayerOps(TN2d)가 EditObjects로 한다.
    ROCKS_PROPERTY(EditorOnly)
    ObjectRefArray<TerrainEditLayer> editLayers;

    // region 하나의 한 변이 갖는 component 수다(Docs/Design/Terrain 9.8.2절 — UE GridSize). 0이면
    // region을 만들지 않고 component를 이 Actor가 갖는다. 바꾸는 길은 TerrainTools의
    // ChangeTerrainGridSize뿐이다(component를 새 격자의 region으로 함께 옮긴다).
    ROCKS_PROPERTY(EditorOnly, DisplayOnly, Category = "Terrain", DisplayName = "Region Grid Size",
                   Help =
                       "Number of components along one side of a region. 0 means the terrain has "
                       "no regions.")
    int32 gridSizeInComponents = 0;

    // 앞으로 만드는 region이 가까울 때만 로드되는지다(UE bAreNewLandscapeActorsSpatiallyLoaded).
    // 이미 있는 region은 바꾸지 않는다.
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Terrain",
                   DisplayName = "New Regions Spatially Loaded",
                   Help = "Whether regions created from now on are loaded only when a streaming "
                          "source is near. Existing regions do not change.")
    bool newRegionsSpatiallyLoaded = true;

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

private:
    ROCKS_NATIVE() bool grassEnabled_ = true;
};

} // namespace rocks
