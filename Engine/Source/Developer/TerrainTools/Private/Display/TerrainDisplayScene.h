#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <World/Terrain/SceneTerrainOverlay.h>

#include "TerrainDisplayComponent.h"
#include "TerrainDisplayMaterialCache.h"
#include "TerrainDisplayPlanes.h"

namespace rocks {

class NamePool;
class RenderMaterialScene;
class RenderTerrainScene;
class TerrainComponent;
class TerrainInfo;
class TerrainWorldSubsystem;

} // namespace rocks

namespace rocks::terrain {

// TerrainWorldDisplay가 보일 것이 있는 동안 갖는 상태다(Docs/Design/Terrain 7.8.3절·7.8.4절):
// 지형과 component마다 보인 표시, 만든 머티리얼과 텍스처. 바뀐 component만 다시 정한다.
//
// 표시를 정하는 규칙(Show)은 TerrainDisplaySceneShow.cpp, 언제 다시 정하는지는
// TerrainDisplayScene.cpp에 있다. 스레드: World의 게임 스레드 전용이다.
class TerrainDisplayScene final {
public:
    TerrainDisplayScene(World& world, TerrainLayerColorSource& colors) noexcept
        : world_(world), colors_(colors) {
    }

    TerrainDisplayScene(const TerrainDisplayScene&) = delete;
    TerrainDisplayScene& operator=(const TerrainDisplayScene&) = delete;

    // 연결이 있는 접점으로 부른다(계약: scene.ConnectionSerial() != 0).
    void Update(const TerrainWorldDisplay::Inputs& inputs, RenderTerrainScene& scene,
                RenderMaterialScene& materials) noexcept;

    // 표시를 모두 걷고 만든 것을 놓는다. 부른 뒤에는 파괴만 한다.
    void Clear() noexcept;

private:
    // 지형 하나다.
    struct TerrainState {
        Guid guid{};
        uint64 serial = 0;
        uint64 componentsRevision = 0;
        uint64 selectionRevision = 0;
        TerrainComponentTexels texels;
        // 칸 키 행 우선 순서다.
        Array<TerrainDisplayComponent> components{TerrainAllocator()};
        HashMap<ObjectHandle, uint32> indices{TerrainAllocator()};
        // 붓을 보이는 component의 번호다.
        Array<uint32> brushed{TerrainAllocator()};
        // 원형 붓이 걸친 칸(양 끝 포함)이다. 걸친 칸이 없으면 min > max다.
        IntVec2 brushMin{0, 0};
        IntVec2 brushMax{-1, -1};
        // 색인이 아직 있는지와, 이번 Update()에 모든 component를 다시 정할지다.
        bool found = false;
        bool refresh = false;
        // component 목록을 맞추지 못했는지다. 입력이 바뀌면 다시 한다.
        bool syncFailed = false;
    };

    // 한 Update() 동안의 값이다.
    struct Frame {
        const TerrainWorldDisplay::Inputs& inputs;
        RenderTerrainScene& scene;
        RenderMaterialScene& materials;
        NamePool& names;
        uint64 connection = 0;
        // 편집 모드가 꺼져 있을 때를 반영한 보기 모드다.
        TerrainViewMode mode = TerrainViewMode::Normal;
        // 보일 붓이다. 붓이 있는 지형은 inputs.brushTerrain이다.
        TerrainDisplayBrush brush = TerrainDisplayBrush::None;
        // 앞 Update()와 견준 결과다: 모두 다시 정할지, 붓이 바뀌었는지.
        bool refresh = false;
        bool brushChanged = false;
    };

    // 새로 정한 표시다. 보내고 나면 component의 기록으로 옮기고, 실패하면 놓는다.
    struct Next {
        InlineArray<SceneMaterialRef, TerrainDisplayMaterials::LodColorCount> base;
        InlineArray<SceneTerrainOverlay, TerrainDisplayComponent::MaxMaterials> overlays;
        InlineArray<RuntimeMaterialId, TerrainDisplayComponent::MaxMaterials> materials;
        InlineArray<TerrainDisplayTextureUse, TerrainDisplayComponent::MaxWeightmaps> weightmaps;
        TerrainDisplayBrush brush = TerrainDisplayBrush::None;
    };

    // 원형 붓의 머티리얼 하나와, 그것을 보이는 component의 수다.
    struct BrushMaterial {
        RuntimeMaterialId id;
        usize users = 0;
    };

    // 언제 다시 정하는지다(TerrainDisplayScene.cpp).
    void UpdateBrushMaterial(const Frame& frame) noexcept;
    // 붓 머티리얼의 값을 정한다. 그림이 있으면 텍스처도 맞춘다.
    Result<void> ApplyBrush(const Frame& frame, const TerrainBrushDisplay& brush,
                            BrushMaterial& material) noexcept;
    // 그 붓이 쓰는 머티리얼이다. 원형 붓이 아니면 null이다.
    BrushMaterial* FindBrushMaterial(TerrainDisplayBrush brush) noexcept;
    // 더는 보이지 않는 붓의 머티리얼과 렌더 텍스처를 놓는다.
    void ReleaseUnusedBrushes(const Frame& frame) noexcept;
    void ReleaseBrush(RenderTerrainScene* scene, RenderMaterialScene* materials,
                      BrushMaterial& material) noexcept;
    // 색인에서 사라진 지형과 component의 표시를 걷고 새것의 자리를 만든다.
    void SyncTerrains(const Frame& frame, const TerrainWorldSubsystem& subsystem) noexcept;
    void ShowTerrain(const Frame& frame, TerrainState& terrain, const TerrainInfo& info) noexcept;
    TerrainState* Find(const TerrainInfo& info) noexcept;
    Result<TerrainState*> Add(const TerrainInfo& info) noexcept;
    Result<void> SyncComponents(const Frame& frame, TerrainState& terrain,
                                const TerrainInfo& info) noexcept;
    void PlaceBrush(const Frame& frame, TerrainState& terrain,
                    const TerrainInfo& info) const noexcept;
    bool IsUnderBrush(const Frame& frame, const TerrainState& terrain,
                      const TerrainDisplayComponent& entry) noexcept;
    bool IsStale(const Frame& frame, const TerrainDisplayComponent& entry, const TerrainInfo& info,
                 bool selectionChanged) noexcept;
    void ShowAll(const Frame& frame, TerrainState& terrain, const TerrainInfo& info) noexcept;
    void ShowStale(const Frame& frame, TerrainState& terrain, const TerrainInfo& info,
                   bool selectionChanged) noexcept;
    void ShowBrush(const Frame& frame, TerrainState& terrain, const TerrainInfo& info) noexcept;
    // Show를 부르고 붓을 보이는 component의 목록(TerrainState::brushed)을 맞춘다.
    void ShowTracked(const Frame& frame, TerrainState& terrain, const TerrainInfo& info,
                     uint32 index) noexcept;
    void Drop(RenderTerrainScene* scene, RenderMaterialScene* materials,
              TerrainDisplayComponent& entry) noexcept;
    void NoteFailure(ErrorCode error) noexcept;
    void ReportFailures() noexcept;

    // component의 표시를 정해 보낸다. 실패하면 앞 표시가 남는다(TerrainDisplaySceneShow.cpp).
    void Show(const Frame& frame, const TerrainState& terrain, const TerrainInfo& info,
              TerrainDisplayComponent& entry) noexcept;
    Result<void> ShowComponent(const Frame& frame, const TerrainState& terrain,
                               const TerrainInfo& info, TerrainDisplayComponent& entry,
                               TerrainComponent& component) noexcept;
    Result<void> UpdateData(const Frame& frame, const TerrainState& terrain,
                            const TerrainInfo& info, TerrainDisplayComponent& entry,
                            const TerrainComponent& component, bool wantsRegion,
                            bool wantsContribution) noexcept;
    Result<void> AddViewMode(const Frame& frame, const TerrainState& terrain,
                             const TerrainDisplayComponent& entry, Next& next) noexcept;
    Result<void> AddLayerDebug(const Frame& frame, const TerrainState& terrain,
                               const TerrainDisplayComponent& entry, Next& next) noexcept;
    Result<void> AddLayerUsage(const Frame& frame, const TerrainState& terrain,
                               const TerrainDisplayComponent& entry, Next& next) noexcept;
    Result<void> AddTools(const Frame& frame, const TerrainState& terrain,
                          const TerrainDisplayComponent& entry, bool hasRegion,
                          Next& next) noexcept;
    Result<RuntimeMaterialId> UseMaterial(const Frame& frame, const TerrainDisplayMaterialKey& key,
                                          Next& next) noexcept;
    LinearColor LayerColor(const AssetId& layerInfo) noexcept;
    void ReleaseUses(RenderTerrainScene* scene, RenderMaterialScene* materials,
                     Span<const RuntimeMaterialId> ids,
                     Span<const TerrainDisplayTextureUse> textures) noexcept;
    static void ReleaseData(RenderTerrainScene* scene, TerrainDisplayComponent& entry) noexcept;

    World& world_;
    TerrainLayerColorSource& colors_;
    Array<TerrainState> terrains_{TerrainAllocator()};
    TerrainDisplayMaterialCache materials_;
    TerrainDisplayPlanes planes_;
    // 원형 붓의 머티리얼이다. 붓이 움직이면 값만 바꾼다.
    BrushMaterial circleBrush_;
    BrushMaterial imageBrush_;
    // 마지막으로 보인 붓 그림과 그 텍스처다. 붓이 사라지면 렌더 텍스처만 놓는다: 포인터가 지형을
    // 드나들 때마다 mip을 다시 만들지 않는다.
    SharedPtr<const TerrainBrushImage> brushImage_;
    TerrainDisplayTextureUse brushTexture_;
    // 붓 머티리얼의 값을 정하지 못했는지다. 입력이나 연결이 바뀌면 다시 한다.
    bool brushFailed_ = false;
    // 자리를 만들지 못한 지형과 그때의 상태 번호다(프레임마다 다시 하지 않는다).
    uint64 addFailedSerial_ = 0;
    uint64 addFailedState_ = 0;
    // 앞 Update()가 본 번호다.
    uint64 connection_ = 0;
    uint64 stateRevision_ = 0;
    uint64 brushRevision_ = 0;
    uint64 colorRevision_ = 0;
    HashMap<Guid, LinearColor> layerColors_{TerrainAllocator()};
    bool warnedManyLayers_ = false;
    bool warnedLayerColor_ = false;
    // 이번 Update()가 다시 정한 component 수와 실패, 그리고 이미 알렸는지다.
    usize shown_ = 0;
    usize failures_ = 0;
    ErrorCode firstFailure_ = ErrorCode::None;
    bool reported_ = false;
    // 다시 쓰는 임시 저장소다.
    Array<uint8> weights_{TerrainAllocator()};
    Array<uint8> chain_{TerrainAllocator()};
    Array<uint32> brushNext_{TerrainAllocator()};
};

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
