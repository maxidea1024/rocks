#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/IndexPool.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshCards.h>
#include <Renderer/DirtyElementList.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/RadiaSettings.h>
#include <Renderer/RadiaSurfaceCache.h>
#include <Renderer/RadiaSurfaceFeedback.h>
#include <Renderer/RadiaTerrain.h>
#include <Renderer/SceneInstance.h>
#include <Renderer/SceneInstanceMap.h>

namespace rocks::render {

class RadiaMeshCardTable;
class RenderScene;
struct RadiaMeshCardSet;

// 장면 카드가 없다는 마커다.
inline constexpr uint32 NoRadiaMeshCards = NumericLimits<uint32>::Max();

// 카드 해상도를 정하는 view다.
struct RadiaSceneView {
    Vec3d origin;
    // 카드를 두는 거리(cm)다(전역 거리장의 가장 큰 clipmap 반 크기 + 여유).
    double maxDistance = 0.0;
    // 장면 세부 배율이다. 크면 더 낮은 해상도의 카드도 둔다.
    float detail = 1.0f;
    bool orthographic = false;
};

// 한 프레임의 입력이다.
struct RadiaSceneInput {
    // 비어 있으면 카드를 놓거나 빼지 않는다.
    Span<const RadiaSceneView> views;
    // 카드를 둘 지형이다. 앞 갱신에 있던 지형이 빠지면 그 카드를 뺀다.
    Span<const RadiaTerrain> terrains;
    RadiaSettings settings;
    // surface cache 해상도 배율이다(바뀌면 atlas를 다시 만든다).
    float resolution = 1.0f;
    // 부를 때마다 커진다.
    uint64 frame = 0;
};

// 인스턴스나 지형 component 하나에 놓은 카드 묶음이다. 카드 공간은 world에서 원점을 빼고
// 회전(뒤집힘 포함)을 되돌린 공간이고 크기는 world와 같다.
struct RadiaMeshCards {
    // 카드를 놓은 인스턴스다. terrain이면 row는 RenderTerrainTable의 행이고 slot은 0이다.
    SceneInstance instance;
    // 어느 카드를 놓았는가다(RadiaMeshCardSet::serial, 지형이면 0).
    uint64 cardSerial = 0;
    // 지형이다. 카드는 위(+Z)에서 내려다보는 한 장이고, 표본은 깊이를 견주지 않는다.
    bool terrain = false;
    // 지형의 GPU Scene 행이다(메시는 SceneInstanceGpuRow로 찾는다).
    uint32 terrainGpuRow = 0;
    // 지형이 surface cache의 directional 그림자를 드리우는가다(메시는 거리장 객체의 값을 쓴다).
    bool terrainCastsShadow = false;
    Vec3d origin;
    // 메시 X·Y·Z축의 world 방향(단위)과 배율이다.
    Vec3d axes[3];
    Vec3d scale;
    // 세 축이 왼손·오른손을 바꾼 변환이다.
    bool mirrored = false;
    bool mostlyTwoSided = false;
    bool emissive = false;
    // 카드 번호 구간이다.
    uint32 firstCard = 0;
    uint32 cardCount = 0;
    // 방향마다 그 방향 카드의 bit(구간 안의 번호)이다.
    uint32 directionMasks[RenderMeshCardDirections] = {};
    // 마지막으로 본 RenderScene::MaterialStamp다(지형은 RadiaTerrain::contentStamp).
    uint64 materialStamp = 0;
    // 묶음 인스턴스의 머티리얼 입력(random, custom data, 세대)의 해시다. 낱개 행은 0이다.
    uint64 instanceValues = 0;
};

// 장면 카드 하나다.
struct RadiaCard {
    uint32 meshCards = NoRadiaMeshCards;
    // 메시 카드 목록에서의 번호와 방향이다.
    uint32 sourceCard = 0;
    uint32 direction = 0;
    // 카드 공간 가운데와, 카드 축마다의 반 크기(cm — z는 1 이상)다.
    Vec3 center;
    Vec3 halfExtent;
    // 카드 축이 카드 공간의 어느 축인가다(축 × 2 + 부호, 부호 1 = +).
    uint32 localAxisX = 0;
    uint32 localAxisY = 0;
    uint32 localAxisZ = 0;
    // world 가운데와 축(단위)이다. z는 카드가 보는 쪽이고, −z를 보는 카메라에서 x가 오른쪽, y가
    // 위다.
    Vec3d origin;
    Vec3 axisX;
    Vec3 axisY;
    Vec3 axisZ;
};

// 장면 하나의 카드와 surface cache다(Docs/Design/Renderer 37.5f절 3.4 — UE FLumenSceneData의 CPU
// 쪽). 인스턴스 묶음은 인스턴스마다 따로 놓는다(55.5절 RSI3b). 장면 적용의 변경 행으로 후보를
// 고치고, view와 가까운 인스턴스에 카드를 놓고, 거리로 카드의 해상도를 정한다. 장면마다 하나이고 그
// 장면의 view가 함께 쓴다.
//
// 사용 예(렌더 lane — 장면 적용 뒤):
//   (void)radia.Update(scene, meshCards, input);
//   for (const RadiaCapture& capture : radia.SurfaceCache().Captures()) { ... }
//   (void)tables.Update(radia, gpuScene);            // 셰이더가 읽는 표(RadiaSceneTables)
//   radia.MarkUploaded();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaScene {
public:
    explicit RadiaScene(Allocator& allocator) noexcept;
    RadiaScene(const RadiaScene&) = delete;
    RadiaScene& operator=(const RadiaScene&) = delete;

    // 한 프레임을 진행한다. 직전 적용을 보지 못했으면(처음, 실패 뒤) 카드를 모두 놓고 다시 훑는다.
    // 오류: 할당 실패(카드를 모두 놓는다. 다음 갱신이 다시 만든다).
    Result<void> Update(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                        const RadiaSceneInput& input) noexcept;

    // 화면이 읽은 카드 자리의 판이다(37.5l절). 다음 Update가 한 번 쓴다. 다시 넣으면 앞의 것을
    // 바꾼다. 오류: 할당 실패(되먹임이 없는 것으로 본다).
    Result<void> SetFeedback(Span<const uint8> board) noexcept;

    // 카드를 모두 놓는다. 다음 Update가 전체를 다시 훑는다.
    void Clear() noexcept;

    // 카드를 둘 수 있는 인스턴스 수와, 카드를 놓은 인스턴스 수다.
    uint32 CandidateCount() const noexcept {
        return static_cast<uint32>(groups_.Size());
    }

    uint32 PlacedCount() const noexcept {
        return meshCards_.LiveCount();
    }

    // 장면 인스턴스의 카드 묶음 번호다(없으면 NoRadiaMeshCards). 낱개 행의 자리는 0이다.
    uint32 MeshCardsOf(uint32 sceneRow, uint32 slot = 0) const noexcept {
        return MeshCardsIn(groupOf_.Get(SceneInstance{sceneRow, slot}));
    }

    // 지형 행의 카드 묶음 번호다(없으면 NoRadiaMeshCards).
    uint32 MeshCardsOfTerrain(uint32 terrainRow) const noexcept {
        return MeshCardsIn(terrainRow < groupOfTerrain_.Size() ? groupOfTerrain_[terrainRow]
                                                               : NoGroup);
    }

    // 이번 갱신에서 찍을 카드 가운데 지형의 것이 있는가다. 있으면 지형 자료에 LOD 0 블록이 든다.
    bool CapturesTerrain() const noexcept;

    // 카드 묶음 번호의 끝과, 그 번호를 쓰는가와, 묶음이다.
    uint32 MeshCardsSlotCount() const noexcept {
        return meshCards_.SlotCount();
    }

    bool HasMeshCards(uint32 index) const noexcept {
        return index < meshCards_.SlotCount() && meshCards_.IsLive(index);
    }

    const RadiaMeshCards& MeshCards(uint32 index) const noexcept {
        return meshCards_[index];
    }

    // 카드 번호의 끝과 카드다(빈 번호의 meshCards는 NoRadiaMeshCards다).
    uint32 CardSlotCount() const noexcept {
        return cardRanges_.Size();
    }

    const RadiaCard& Card(uint32 index) const noexcept {
        return cards_[index];
    }

    // 카드를 놓은 인스턴스의 world 경계다. index는 쓰는 번호여야 한다.
    const Box<double>& MeshCardsBounds(uint32 index) const noexcept {
        return groups_[GroupOf(meshCards_[index])].bounds;
    }

    // MarkUploaded 뒤에 바뀐 카드 묶음이다. 바뀐 카드와 페이지는 SurfaceCache에 있다.
    Span<const ElementRange> DirtyMeshCards() const noexcept {
        return dirtyMeshCards_.Ranges();
    }

    RadiaSurfaceCache& SurfaceCache() noexcept {
        return cache_;
    }

    const RadiaSurfaceCache& SurfaceCache() const noexcept {
        return cache_;
    }

    // 카드를 모두 놓은 횟수다. 바뀌면 이전 표와 atlas의 내용이 모두 뜻을 잃는다.
    uint64 ResetCount() const noexcept {
        return resetCount_;
    }

    void MarkUploaded() noexcept;

private:
    static constexpr uint32 NoGroup = SceneInstanceMap::None;
    static constexpr uint32 DistanceBins = 16;

    // 카드를 둘 수 있는 인스턴스나 지형이다.
    struct Group {
        // 후보인 인스턴스다. terrain이면 row는 지형 행이고 slot은 0이다.
        SceneInstance instance;
        // 놓을 카드다(RadiaMeshCardSet::serial, 지형이면 0). LOD를 바꿔도 카드가 같으면 그대로다.
        uint64 cardSerial = 0;
        bool terrain = false;
        // 지형이면 이번 입력의 terrains 번호다(이번 입력에 없으면 NoGroup).
        uint32 terrainIndex = NoGroup;
        uint32 meshCards = NoRadiaMeshCards;
        Box<double> bounds;
        double largestHalfExtent = 0.0;
        bool emissive = false;
        // 놓을 카드가 있다. 카드가 모두 작거나 축이 직각이 아니면 거짓이고, 행이 바뀌면 다시 본다.
        bool placeable = true;
    };

    // 프레임마다 정하는 값이다.
    struct FrameValues;

    struct Placement {
        double distanceSquared = 0.0;
        uint32 group = 0;
    };

    struct LevelRequest {
        uint32 card = 0;
        uint32 level = 0;
        uint32 page = RadiaAllPages;
        uint32 bin = 0;
    };

    uint32 MeshCardsIn(uint32 group) const noexcept {
        return group != NoGroup ? groups_[group].meshCards : NoRadiaMeshCards;
    }

    // 놓은 카드 묶음의 무리 번호다.
    uint32 GroupOf(const RadiaMeshCards& placed) const noexcept {
        return placed.terrain ? groupOfTerrain_[placed.instance.row]
                              : groupOf_.Get(placed.instance);
    }

    // group의 번호를 적는다.
    void SetGroupNumber(const Group& group, uint32 number) noexcept {
        if (group.terrain) {
            groupOfTerrain_[group.instance.row] = number;
        } else {
            groupOf_.Set(group.instance, number);
        }
    }

    Result<void> Refresh(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                         const RadiaSceneInput& input) noexcept;
    Result<void> UpdateRow(uint32 row, const RenderScene& scene, const RadiaMeshCardTable& meshes,
                           float minCardSize) noexcept;
    // 지형의 무리를 이번 입력과 맞춘다.
    Result<void> UpdateTerrains(const RadiaSceneInput& input) noexcept;
    Result<void> UpdateTerrain(uint32 index, const RadiaTerrain& terrain,
                               const RadiaSettings& settings) noexcept;
    // 인스턴스 하나를 후보에 넣거나 고친다. 너무 작으면 뺀다. instance의 자리는 열려 있고 비어 있지
    // 않다.
    Result<void> UpdateInstance(const SceneInstance& instance, const RadiaMeshCardSet& set,
                                const RenderScene& scene, float minCardSize) noexcept;
    // 후보가 있으면 뺀다.
    Result<void> RemoveInstance(const SceneInstance& instance) noexcept;
    // 행의 후보를 모두 빼고 행을 닫는다.
    Result<void> RemoveRow(uint32 row) noexcept;
    Result<void> RemoveGroup(uint32 group) noexcept;
    // 놓은 카드 가운데 뺄 것을 removals_에 담고, 머티리얼이 바뀐 카드를 다시 찍게 한다.
    Result<void> CollectRemovals(const RenderScene& scene, const RadiaSceneInput& input,
                                 const FrameValues& values) noexcept;
    // 거리의 제곱이 distanceSquared인 후보에 카드를 둘 만한가다.
    bool IsVisible(const Group& group, double distanceSquared,
                   const FrameValues& values) const noexcept;
    // 카드를 놓을 후보를 가까운 순서로 placements_에 담는다.
    Result<void> CollectPlacements(const RenderScene& scene, const RadiaSceneInput& input,
                                   const FrameValues& values) noexcept;
    Result<void> CullGroups(const RenderScene& scene, const RadiaMeshCardTable& meshes,
                            const RadiaSceneInput& input, const FrameValues& values) noexcept;
    Result<void> PlaceMeshCards(uint32 group, const RenderScene& scene,
                                const RadiaMeshCardTable& meshes,
                                const RadiaSceneInput& input) noexcept;
    Result<void> RemoveMeshCards(uint32 group) noexcept;
    // 카드의 world 값을 다시 계산한다.
    Result<void> TransformCards(uint32 meshCards) noexcept;
    Result<void> SelectLevels(const RadiaSceneInput& input, const FrameValues& values) noexcept;
    Result<void> SelectCardLevel(uint32 card, const RadiaMeshCards& owner,
                                 const RadiaSceneInput& input, const FrameValues& values) noexcept;
    // 화면이 원한 고해상도 페이지다: 있으면 썼다고 적고 없으면 요청한다.
    Result<void> SelectDetailPages(const RadiaSceneInput& input) noexcept;
    Result<void> BuildRequests(uint32 limit) noexcept;
    // 메시 카드의 축으로 옮긴 view 위치(localViews_)를 채운다.
    Result<void> FillLocalViews(const RadiaMeshCards& owner, const RadiaSceneInput& input) noexcept;
    // localViews_에서 카드의 상자까지의 가장 가까운 거리다.
    double DistanceToCard(const RadiaCard& card) const noexcept;
    // distance는 급한 순서를 정하는 거리(cm)다.
    Result<void> AddRequest(uint32 card, uint32 level, uint32 page, double distance) noexcept;

    Array<Group> groups_;
    SceneInstanceMap groupOf_;
    // 지형 행마다의 무리다.
    Array<uint32> groupOfTerrain_;
    // 후보를 둔 장면 행이다(중복 없음). 닫힌 행은 다음 CollectPlacements가 뺀다.
    Array<uint32> candidateRows_;
    // 장면 행마다, candidateRows_에 있는가다.
    Array<uint8> isRowListed_;
    IndexPool<RadiaMeshCards> meshCards_;
    Array<RadiaCard> cards_;
    ElementRangeAllocator cardRanges_;
    RadiaSurfaceCache cache_;
    DirtyElementList dirtyMeshCards_;
    // 프레임마다 다시 채우는 목록이다.
    Array<Placement> placements_;
    Array<uint32> removals_;
    Array<LevelRequest> levelRequests_;
    Array<RadiaPageRequest> requests_;
    // 카드 공간으로 옮긴 view 위치다.
    Array<Vec3d> localViews_;
    Array<uint8> feedback_;
    RadiaFeedbackPages feedbackPages_;
    uint32 binCounts_[DistanceBins] = {};
    Allocator* allocator_;
    uint64 appliedCount_ = 0;
    uint64 resetCount_ = 0;
    // 카드와 atlas의 내용을 정하는 값이다. 바뀌면 카드를 모두 다시 놓는다.
    float minCardSize_ = 0.0f;
    float terrainMargin_ = 0.0f;
    float cachedExposure_ = 0.0f;
    RadiaDilation dilation_ = RadiaDilation::None;
    bool synced_ = false;
};

// 장면 행이 Radia 장면에 들어가는 종류인가다(37.5f절 1 — 메시에 카드가 있는지와 크기는 보지
// 않는다).
ROCKS_RENDERER_API bool IsRadiaRow(const RenderScene& scene, uint32 row) noexcept;

} // namespace rocks::render
