#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowChange.h>
#include <Renderer/VirtualShadowTerrainLod.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

class PolyteRowSource;
class RenderMaterialTable;
class RenderScene;
class TerrainPolyteChoice;
struct RenderViewResult;

// 그리는 거리와 LOD를 화면마다 기억하는 칸의 수다.
inline constexpr uint32 VirtualShadowViewSlots = 32;

// 칸이 없다는 번호다.
inline constexpr uint32 NoVirtualShadowViewSlot = NumericLimits<uint32>::Max();

// 물체가 이만큼의 갱신 동안 바뀌지 않으면 정적 층으로 옮긴다(UE
// r.Shadow.Virtual.Cache.StaticSeparate의 100프레임).
inline constexpr uint32 VirtualShadowStillUpdates = 100;

// 정적 물체의 머티리얼 값이나 묶음의 자리가 쉬지 않고 이만큼 이어 바뀌면 동적 층으로 옮긴다.
inline constexpr uint32 VirtualShadowStaticChangeLimit = 4;

// VirtualShadowStateView::worldOffsetShift의 특별한 값이다: 이번에 방향광을 읽지 않는다. 직교
// 화면이라 WPO를 단계가 아니라 카메라까지의 거리로 끈다.
inline constexpr int32 VirtualShadowNoDirectionalShift = NumericLimits<int32>::Max();
inline constexpr int32 VirtualShadowOrthographicShift = NumericLimits<int32>::Max() - 1;

// 가상 그림자를 읽는 화면 하나다.
struct VirtualShadowStateView {
    // 프레임이 바뀌어도 같은 화면을 가리키는 값이다(VirtualShadowMapList::AddClipmap의 viewKey).
    uint64 key = 0;
    const RenderViewResult* view = nullptr;
    // 이 화면의 방향광 맵에 준 VirtualShadowMapList::SetWorldOffsetShift의 값이나 위의 특별한
    // 값이다. 달라지면 WPO가 거리로 꺼지는 물체의 층이 단계마다 바뀐다.
    int32 worldOffsetShift = VirtualShadowNoDirectionalShift;
};

// VirtualShadowSceneState::Update의 입력이다. 부르는 동안만 읽는다.
struct VirtualShadowStateInputs {
    const RenderScene* scene = nullptr;
    const PolyteRowSource* polyte = nullptr;
    // 그림자를 드리우는 장면 행(오름차순)이다. VirtualShadowCasters::Collect의 rows와 같다.
    Span<const uint32> casterRows;
    // 이번 프레임에 가상 그림자를 읽는 화면이다.
    Span<const VirtualShadowStateView> views;
    // 이번에는 읽지 않지만 방향광의 페이지를 남겨 둔 화면의 key다. views와 더해
    // VirtualShadowViewSlots개를 넘지 않는다.
    Span<const uint64> idleViews;
    // 지역 광원에서 물체의 그리는 거리를 재는 화면 전부다.
    Span<const RenderViewResult> screens;
    // 지역 광원의 맵에 지형을 그리는 LOD다(그 화면의 RenderViewResult::terrainLods). 지형이 없으면
    // 빈다.
    Span<const float> localTerrainLods;
    // 지형이 그림자를 드리우는가와, 지형을 대신하는 Polyte의 선택이다(null이면 대신하지 않는다).
    bool terrain = false;
    const TerrainPolyteChoice* terrainPolyte = nullptr;
    const RenderMaterialTable* materials = nullptr;
    WorkerScheduler* scheduler = nullptr;
};

// 장면 하나에서, 가상 그림자의 풀에 그려 둔 물체의 상태를 기억하고 지금 장면과 견줘 다시 그릴
// 상자를 낸다. 물체를 정적 층과 동적 층 가운데 어디에 그릴지도
// 정한다(Docs/Design/VirtualShadows 9.1절, 9.2절).
//
// 장면의 변경 목록을 받지 않는다. 그림자가 바뀌는 까닭의 여럿(Polyte의 page가 처음 올라옴, GPU 행이
// 늦게 옴, 그리는 거리의 경계)이 변경 목록에 없기 때문이다. Update를 부르지 않은 프레임이 사이에
// 있어도 빠지는 것이 없다.
//
// 알리지 않는 것이 하나 있다: 인스턴스 묶음이 카메라의 거리로 자르는 자리(fadeEndDistance)가 그
// 경계를 지난 것이다. 그런 자리의 그림자는 덮는 페이지를 다음에 그릴 때 나타나거나 사라진다(UE와
// 같다).
//
// 사용 예(프레임마다. 맵의 목록을 정한 뒤, 물체를 고르기 전이다):
//   if (auto updated = state.Update(inputs); !updated) {
//       maps.Reset(); // 그려 둔 것을 모두 버린다. 기억이 앞서 나가도 틀리지 않는다.
//       return updated;
//   }
//   for (const VirtualShadowChange& change : state.Changes()) { ... 페이지를 버린다 ... }
//   const bool still = state.IsStatic(row);
//
// 스레드: 렌더 lane 전용이다. 행이 많으면 Update가 worker를 쓴다.
class ROCKS_RENDERER_API VirtualShadowSceneState {
public:
    explicit VirtualShadowSceneState(Allocator& allocator) noexcept;
    VirtualShadowSceneState(const VirtualShadowSceneState&) = delete;
    VirtualShadowSceneState& operator=(const VirtualShadowSceneState&) = delete;

    // 지금 장면과 견주고 기억을 지금 것으로 바꾼다. 오류: 화면이 너무 많으면 InvalidArgument, 할당
    // 실패면 OutOfMemory다. 오류가 나면 그려 둔 페이지를 모두 버려야 한다(기억의 일부만 바뀌었을 수
    // 있다).
    Result<void> Update(const VirtualShadowStateInputs& inputs) noexcept;

    // 마지막 Update가 찾은 상자다. 정적 층에 닿는 것과 닿지 않는 것이 섞여 있고 서로 겹칠 수 있다.
    Span<const VirtualShadowChange> Changes() const noexcept {
        return changes_.View();
    }

    // 그림자를 드리우는 장면 행을 정적 층에 그리는가다. WPO가 거리로 꺼지는 물체면
    // (IsOffsetByDistance) WPO가 꺼지는 맵에서만 그렇다. 마지막 Update가 보지 않은 행이면 거짓이다.
    bool IsStatic(uint32 row) const noexcept {
        return row < rows_.Size() && IsStaticFlags(rows_[row].flags);
    }

    // 변환이 그대로여도 그림자가 늘 달라지는 물체(스킨 메시, 켜진 WPO, 입자)인가다. 이런 물체가
    // 덮는 페이지는 다음 프레임에 다시 그린다(9.4절). 마지막 Update가 보지 않은 행이면 거짓이다.
    bool Deforms(uint32 row) const noexcept {
        return row < rows_.Size() && (rows_[row].flags & RowPresent) != 0 &&
               (rows_[row].flags & (RowDeforms | RowOffsetByDistance)) != 0;
    }

    // WPO가 꺼지는 맵에서는 변하지 않는 물체인가다. IsStatic과 Deforms가 함께 참일 수 있고, 어느
    // 쪽인지는 맵마다 다르다(VirtualShadowRowInMap). 마지막 Update가 보지 않은 행이면 거짓이다.
    bool IsOffsetByDistance(uint32 row) const noexcept {
        constexpr uint32 Needed = RowPresent | RowOffsetByDistance;
        return row < rows_.Size() && (rows_[row].flags & Needed) == Needed;
    }

    // 그림자를 드리우는 장면 행을 이번에 그리지 못했다. 다음 Update가 그 행의 상자를 다시
    // 낸다(9.6절). 다시 하면 그려질 수 있는 것만 적는다. 늘 변하는 물체는 덮는 페이지가 언제나 다시
    // 그려지므로 무동작이다. 마지막 Update가 보지 않은 행도 무동작이다.
    void ReportUndrawn(uint32 row) noexcept;
    // 지형 component(RenderTerrainTable의 행)를 이번에 그리지 못했다. 규칙은 ReportUndrawn과 같다.
    void ReportUndrawnTerrain(uint32 row) noexcept;
    // 셰이딩 bin들(번호 오름차순, 겹쳐도 된다)을 그리지 못했다. 그 bin을 쓰는 Polyte 물체를 모두
    // 적는다. polyte는 마지막 Update에 준 것과 같은 장면의 것이다.
    void ReportUndrawnBins(const PolyteRowSource& polyte, Span<const uint32> bins) noexcept;

    // key인 화면의 칸 번호다. 마지막 Update의 views와 idleViews에 없으면
    // NoVirtualShadowViewSlot이다.
    uint32 SlotOf(uint64 key) const noexcept;

private:
    enum RowFlagBits : uint32 {
        // 그림자를 드리우는 목록에 있다.
        RowPresent = 1u << 0,
        // generation인 물체를 본 적이 있다. 목록에서 빠져도 남는다.
        RowKnown = 1u << 1,
        RowPolyte = 1u << 2,
        // GPU 행이 모두 있다.
        RowComplete = 1u << 3,
        // 상자 밖에도 그려질 수 있다.
        RowUnbounded = 1u << 4,
        // 변환이 그대로여도 늘 달라진다.
        RowDeforms = 1u << 5,
        // WPO가 거리로 꺼진다. 가까운 단계에서는 늘 흔들리고 먼 단계에서는 그대로다.
        RowOffsetByDistance = 1u << 6,
        // 지역 광원에서 그리는 거리 안이다.
        RowInLocalRange = 1u << 7,
        // 움직이지 않으므로 정적 층에 둘 수 있다.
        RowStill = 1u << 8,
        // 마지막 갱신 뒤에 그리지 못했다. ReadRow는 켜지 않으므로 다음 갱신이 이 행을 다시 본다.
        RowUndrawn = 1u << 9,
        // 정점의 움직임을 보지 않는다(RenderShadowCacheBehavior의 Rigid와 Static — 13.3절). 상자는
        // 다시 그리지 않은 동안 그려졌을 수 있는 자리의 합이다.
        RowIgnoresMotion = 1u << 10,
        // 옮겨도 정적 층에 둔다(Static).
        RowAlwaysStatic = 1u << 11
    };

    // 장면 행 하나의 기억이다. 모든 행을 훑으므로 작게 둔다.
    struct Row {
        Vec3d center;
        Vec3 extent;
        uint32 generation = 0;
        uint64 shapeFrame = 0;
        // 머티리얼의 값과, 거리로 자리를 자르는 묶음의 거리가 바뀌면 달라지는 값이다.
        uint32 valueRevision = 0;
        // 그리는 거리 안인 화면 칸의 bit다.
        uint32 views = 0;
        // 마지막으로 바뀐 갱신(updates_)이다.
        uint32 lastChange = 0;
        uint16 flags = 0;
        // 쉬지 않고 이어진 정적 층의 변경 수다.
        uint16 changes = 0;
    };

    static_assert(sizeof(Row) == 64);

    // 지형 component 하나의 기억이다.
    struct TerrainRow {
        Vec3d center;
        Vec3 extent;
        uint32 heightmapRevision = 0;
        uint64 revision = 0;
        // 그림자에 쓰는 머티리얼(LOD마다의 것)의 번호를 섞은 값이다.
        uint64 materials = 0;
        bool present = false;
        bool unbounded = false;
        bool still = false;
        // 마지막 갱신 뒤에 그리지 못했다.
        bool undrawn = false;
    };

    static constexpr usize TerrainLodSlots = usize{VirtualShadowViewSlots} + 1;

    static bool IsStaticFlags(uint32 flags) noexcept {
        constexpr uint32 Needed = RowPresent | RowStill | RowComplete;
        return (flags & Needed) == Needed;
    }

    Result<void> AssignSlots(const VirtualShadowStateInputs& inputs) noexcept;
    Row ReadRow(const VirtualShadowStateInputs& inputs, uint32 row,
                const Row& known) const noexcept;
    bool NeedsUpdate(const Row& known, const Row& now) const noexcept;
    Result<void> FindTouchedRows(const VirtualShadowStateInputs& inputs) noexcept;
    Result<void> UpdateRow(const RenderScene& scene, uint32 row, Row now) noexcept;
    Result<void> UpdateKnownRow(const RenderScene& scene, uint32 row, Row& now) noexcept;
    // now의 상자를 known의 상자까지 감싸게 넓힌다. 이미 그 안이면 known의 상자 그대로다.
    static void JoinBox(Row& now, const Row& known) noexcept;
    static void SetBox(Row& row, const BoxSphereBounds<double>& bounds) noexcept;
    // 바뀐 자리마다 상자를 낸다. seesMoves가 거짓이면 옮기기만 한 자리는 뺀다.
    Result<void> AddSlotChanges(const RenderScene& scene, uint32 row, bool readsValues,
                                bool seesMoves, bool touchesStatic, bool& changed) noexcept;
    Result<void> AddRowBox(const Row& row, bool touchesStatic) noexcept;
    TerrainRow ReadTerrain(const VirtualShadowStateInputs& inputs, uint32 row) const noexcept;
    // WPO를 끄는 단계가 바뀐 화면의 방향광에 이런 물체의 상자를 낸다.
    Result<void> AddMovedShifts() noexcept;
    Result<void> UpdateTerrains(const VirtualShadowStateInputs& inputs) noexcept;
    Result<void> AddTerrainBox(const TerrainRow& row) noexcept;
    // 지형 하나가 이번에 그리는 LOD를 적고, 그려 둔 것과 너무 달라진 화면과 지역 광원에 상자를
    // 낸다. 상자를 이미 모두 냈거나(redrawn) 정적 층에 없으면 적어 둔 것을 비우고 시작한다.
    Result<void> UpdateTerrainLods(const VirtualShadowStateInputs& inputs, uint32 row,
                                   const TerrainRow& now, bool redrawn) noexcept;

    Array<Row> rows_;
    Array<TerrainRow> terrains_;
    // 지형 행마다 TerrainLodSlots개씩, 화면 칸 차례로 있고 끝이 지역 광원의 것이다.
    Array<VirtualShadowTerrainLods> terrainLods_;
    Array<VirtualShadowChange> changes_;
    // 이번 갱신에서 자세히 볼 행이면 1이다.
    Array<uint8> touched_;
    uint64 slotKeys_[VirtualShadowViewSlots] = {};
    // 이번 프레임에 읽는 칸의 화면이다. Update 동안만 뜻이 있다.
    const RenderViewResult* slotViews_[VirtualShadowViewSlots] = {};
    // 칸마다, 그려 둔 페이지의 VirtualShadowStateView::worldOffsetShift다.
    int32 slotShifts_[VirtualShadowViewSlots] = {};
    // 쓰는 칸, 이번 프레임에 읽는 칸, 이번에 새로 받은 칸의 bit다.
    uint32 usedSlots_ = 0;
    uint32 activeSlots_ = 0;
    uint32 freshSlots_ = 0;
    // 이번 프레임에 방향광을 읽는 칸의 bit다.
    uint32 directionalSlots_ = 0;
    // 이번에 slotShifts_가 바뀐 칸의 bit다.
    uint32 movedShifts_ = 0;
    // 갱신마다 하나씩 오른다. 넘쳐도 나이(차)는 맞다.
    uint32 updates_ = 0;
    // 마지막으로 본 장면의 적용(RenderScene::ApplyCount)이다.
    uint64 seenApply_ = 0;
};

} // namespace rocks::render
