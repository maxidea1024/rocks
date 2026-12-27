#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <Core/Optional.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Core/Text/Name.h>
#include <Terrain/Query/TerrainHeightQuery.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainSelection.h>
#endif

namespace rocks {

class TerrainWorldSubsystem;

// 같은 지형 GUID의 proxy·component 색인이다(Docs/Design/Terrain 2.7절 TN2c1 — UE ULandscapeInfo,
// L/Private/Landscape.cpp:6570–7130). World 안에만 있고 저장하지 않는다. 주인(Terrain — 없을 수
// 있다: region만 로드된 경우), sectionBase 순 region 목록, 칸 키(sectionBase / componentSizeQuads)
// → TerrainComponent 테이블, 칸 범위를 갖는다. 크기 셋은 처음 등록된 proxy가 정한다(그래서 크기가
// 다른 지형은 등록 순서에 따라 거부되는 쪽이 다르다 — 오류 상태다). LOD 그룹 키도 처음 proxy가
// 정하고 주인이 등록되면 주인 값이 된다.
//
// 등록·해제는 TerrainWorldSubsystem만 한다(TerrainProxy의 Component 등록 hook 짝과
// TerrainComponent의 OnRegister·OnUnregister가 부른다). 쓰는 쪽은 찾기만 한다.
//
// 사용 예:
//   if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
//       if (const TerrainInfo* info = subsystem->FindInfo(guid)) {
//           const ObjectHandle component = info->FindComponent(IntVec2{1, 0});
//       }
//   }
//
// 수명: subsystem이 소유하고 그 GUID의 마지막 proxy가 해제되거나 World가 끝날 때 사라진다. 포인터는
// 그때까지 유효하다(다른 GUID의 등록·해제에는 옮겨지지 않는다). 그 뒤 다시 등록되면 새 색인이므로
// 오래 들고 있을 때는 GUID로 다시 찾는다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainInfo final {
public:
    explicit TerrainInfo(const Guid& guid) noexcept;
    TerrainInfo(const TerrainInfo&) = delete;
    TerrainInfo& operator=(const TerrainInfo&) = delete;

    // 이 색인의 지형 GUID다(proxy의 terrainGuid).
    const Guid& TerrainGuid() const noexcept {
        return guid_;
    }

    // 주인 Terrain의 handle이다. 등록된 주인이 없으면 null이다.
    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    // 등록된 region 수와 sectionBase (x, y) 사전 순 index의 region handle이다(UE
    // LandscapeProxySortPredicate·Algo::LowerBound — 같은 자리는 나중에 온 것이 앞). index는
    // RegionCount()보다 작아야 한다(계약).
    usize RegionCount() const noexcept {
        return regions_.Size();
    }

    ObjectHandle RegionAt(usize index) const noexcept {
        return regions_[index].proxy;
    }

    // 등록된 proxy 모두다(등록 순 — 주인·두 번째 주인·region). 등록과 해제가 무효로 한다.
    Span<const ObjectHandle> Proxies() const noexcept {
        return proxies_.View();
    }

    // proxy가 이 색인에 등록돼 있는지다(주인·두 번째 주인·region 모두).
    bool IsRegistered(ObjectHandle proxy) const noexcept;

    int32 ComponentSizeQuads() const noexcept {
        return componentSizeQuads_;
    }

    int32 SubsectionSizeQuads() const noexcept {
        return subsectionSizeQuads_;
    }

    int32 NumSubsections() const noexcept {
        return numSubsections_;
    }

    // LOD 그룹 키다(0은 그룹 없음 — TND16). 주인이 등록되거나 주인의 값이 바뀌면 subsystem이
    // 고친다.
    uint32 LodGroupKey() const noexcept {
        return lodGroupKey_;
    }

    // 칸 키의 component handle이다. 없으면 null이다. O(1).
    ObjectHandle FindComponent(IntVec2 key) const noexcept;

    // 칸 키의 충돌 component handle이다(Docs/Design/Terrain 4.6절 1 — UE XYtoCollisionComponentMap,
    // 같은 칸 키의 TerrainComponent와 짝). 없으면 null이다. O(1).
    ObjectHandle FindCollisionComponent(IntVec2 key) const noexcept;

    // 충돌 칸 테이블에 넣은 충돌 component의 칸 키다(없으면 빈 값). O(1).
    Optional<IntVec2> CollisionComponentKey(ObjectHandle component) const noexcept;

    // 충돌 칸 테이블에 넣은 충돌 component 수다(렌더 칸 테이블과 따로 센다). O(1).
    usize CollisionComponentCount() const noexcept {
        return collisionComponents_.Count();
    }

    // 칸 테이블에 넣은 component의 칸 키다(FindComponent의 역방향 테이블). 테이블에 없는
    // component(null 포함)는 빈 값이다. O(1).
    //
    // 사용 예:
    //   if (const Optional<IntVec2> key = info->ComponentKey(component); key.HasValue()) {
    //       const IntVec2 sectionBase{key->x * info->ComponentSizeQuads(), key->y *
    //       info->ComponentSizeQuads()};
    //   }
    Optional<IntVec2> ComponentKey(ObjectHandle component) const noexcept;

    // 칸 키의 component를 넣은 proxy(주인 Terrain 또는 TerrainRegion — weightmap 배치 묶음, 2.4절
    // 규칙 6)다. 칸이 비었으면 null이다. O(1).
    //
    // 사용 예(같은 배치 묶음인지):
    //   const bool sameBatch = info->ComponentProxy(left) == info->ComponentProxy(right);
    ObjectHandle ComponentProxy(IntVec2 key) const noexcept;

    // component의 렌더 값(필드, 자리, 렌더 자료, Render 상태)이 마지막으로 바뀐 번호다. 칸 테이블에
    // 들어올 때도 새 번호다. World 안에서 겹치지 않는다. 칸 테이블에 없으면 0이다. component의
    // 그리기 값을 옮겨 쓰는 쪽(TerrainPolyteSystem)이 다시 옮길지 정할 때 쓴다.
    uint64 RenderRevision(ObjectHandle component) const noexcept;

    usize ComponentCount() const noexcept {
        return components_.Count();
    }

    // 칸 키의 최소·최대(양 끝 포함 — UE XYComponentBounds)다. component가 없으면 거짓이고 out은
    // 그대로다.
    bool ComponentBounds(IntVec2& minimum, IntVec2& maximum) const noexcept;

    // 테이블의 component를 칸 키 행 우선 순서(y 먼저, 그다음 x — TerrainComponentGrid와 같은
    // 규칙)로 out에 담는다(먼저 비운다). 할당 실패는 OutOfMemory(out은 빈다).
    Result<void> ComponentsInRowMajorOrder(Array<ObjectHandle>& out) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 등록 때 주인에 맞추느라 값이 바뀌어 다시 저장해야 하는 proxy 수와 그 handle이다(맞춘 순 —
    // UE ULandscapeInfo::ModifiedPackages, "Save Modified Landscapes"). 에디터(TN2d)가 이 목록으로
    // 레벨을 수정됨으로 두고 저장 뒤 비운다. proxy가 해제되면 빠진다. index는
    // ModifiedProxyCount()보다 작아야 한다(계약).
    usize ModifiedProxyCount() const noexcept {
        return modifiedProxies_.Size();
    }

    ObjectHandle ModifiedProxyAt(usize index) const noexcept {
        return modifiedProxies_[index];
    }

    // 같은 목록 전체다(TransactionHistory::MarkPackages에 넘긴다). 목록이 바뀔 때(등록·해제·
    // TerrainWorldSubsystem::ClearModifiedProxies)까지 유효하다.
    Span<const ObjectHandle> ModifiedProxies() const noexcept {
        return modifiedProxies_.View();
    }

    // 칠 layer 사용 테이블이다(2.7절 TN2c2a — UE ULandscapeInfo::Layers): 주인 targetLayers 순서의
    // 항목이고 주인이 없으면 비어 있다. index는 LayerCount()보다 작아야 한다(계약). 돌려준 참조는
    // 테이블을 다시 만들 때(주인 등록·편집·undo·해제)까지 유효하다.
    usize LayerCount() const noexcept {
        return layers_.Size();
    }

    const TerrainInfoLayer& LayerAt(usize index) const noexcept {
        return layers_[index];
    }

    // 이름의 항목이다. 없으면 nullptr이다. 포인터는 테이블을 다시 만들 때까지 유효하다.
    const TerrainInfoLayer* FindLayer(Name layerName) const noexcept;

    // 편집 선택이다(7.8.2절). 바꿀 때는 TerrainWorldSubsystem::FindSelection으로 얻는다.
    const TerrainSelection& Selection() const noexcept {
        return selection_;
    }

    // World 안에서 이 색인에만 있는 번호다(1부터). 지형이 모두 빠졌다가 같은 GUID로 다시 등록되면
    // 다른 번호가 된다. 색인의 번호나 handle을 기억해 견주는 쪽은 이 번호부터 견준다.
    uint64 Serial() const noexcept {
        return serial_;
    }

    // 칸 테이블에 component가 들어오거나 빠질 때마다 오르는 번호다.
    uint64 ComponentsRevision() const noexcept {
        return componentsRevision_;
    }

    // 칠 layer 사용 테이블의 내용이 바뀔 때마다 오르는 번호다.
    uint64 LayersRevision() const noexcept {
        return layersRevision_;
    }

    // component의 편집 소스(edit layer 값)가 마지막으로 바뀐 번호다. TerrainWorldSubsystem의
    // RequestMerge와 RequestFullMerge가 올린다(편집 소스를 바꾼 쪽은 늘 병합을 예약한다). 병합이
    // 끝났는지와는 관계없다. 바뀐 적이 없으면 0이다. edit layer 값을 그대로 보이는 표시가 다시
    // 만들지 정하는 데 쓴다(7.8.4절).
    uint64 EditRevision(ObjectHandle component) const noexcept;

    // component의 병합 결과나 편집 소스가 마지막으로 바뀐 번호다. 칸 테이블에 들어올 때도 새
    // 번호다. 번호는 World 안에서 겹치지 않아, 같은 번호면 병합 결과도 같다. 칸 테이블에 없으면
    // 0이다. 병합 결과에서 계산한 값을 다시 구할지 정할 때 쓴다(grass map의 생성 키 — 6.8.2절).
    uint64 MergedRevision(ObjectHandle component) const noexcept;
#endif

private:
    friend class TerrainWorldSubsystem;

    struct RegionEntry {
        ObjectHandle proxy{};
        IntVec2 sectionBase{};
    };

    struct ComponentEntry {
        ObjectHandle component{};
        ObjectHandle proxy{};
        // MergedRevision이다. 충돌 칸 테이블과 에디터 데이터가 없는 빌드는 쓰지 않는다.
        uint64 mergedRevision = 0;
        // RenderRevision이다. 충돌 칸 테이블은 쓰지 않는다.
        uint64 renderRevision = 0;
    };

    static uint64 PackKey(IntVec2 key) noexcept;
    static IntVec2 UnpackKey(uint64 packed) noexcept;
    void RecomputeBounds() noexcept;
    // 칸 테이블이 바뀌었다(넣기·빼기). 에디터 데이터 빌드에서는 World 질의 묶음을 버린다.
    void ComponentsChanged() noexcept;
#if ROCKS_WITH_EDITOR_DATA
    void NoteEdited(ObjectHandle component) noexcept;
    void NoteAllEdited() noexcept;
    void DiscardHeightQuery() noexcept;
#endif

    Guid guid_{};
    ObjectHandle owner_{};
    int32 componentSizeQuads_ = 0;
    int32 subsectionSizeQuads_ = 0;
    int32 numSubsections_ = 0;
    uint32 lodGroupKey_ = 0;
    // 등록된 proxy 모두다(등록 순).
    Array<ObjectHandle> proxies_{TerrainAllocator()};
    Array<RegionEntry> regions_{TerrainAllocator()};
    HashMap<uint64, ComponentEntry> components_{TerrainAllocator()};
    // 칸 테이블의 역방향 테이블이다(component → 칸 키 — 해제·예약이 칸 테이블을 훑지 않게).
    // components_와 늘 짝이다.
    HashMap<ObjectHandle, uint64> componentKeys_{TerrainAllocator()};
    // 충돌 칸 테이블과 그 역방향 테이블이다(4.6절 1 — 범위·질의 묶음과 관계없다).
    HashMap<uint64, ComponentEntry> collisionComponents_{TerrainAllocator()};
    HashMap<ObjectHandle, uint64> collisionKeys_{TerrainAllocator()};
    // 지형의 world 변환을 읽지 못했다고 이미 알렸다(TerrainWorldSubsystem::FrameOf). 읽으면 내린다.
    bool frameFailureReported_ = false;
    bool hasBounds_ = false;
    IntVec2 boundsMin_{};
    IntVec2 boundsMax_{};
#if ROCKS_WITH_EDITOR_DATA
    Array<ObjectHandle> modifiedProxies_{TerrainAllocator()};
    Array<TerrainInfoLayer> layers_{TerrainAllocator()};
    // 병합 예약 테이블이다(component → 종류, 지형 전체 종류 — 2.7절 TN2c2a).
    HashMap<ObjectHandle, TerrainMergeKind> mergeRequests_{TerrainAllocator()};
    TerrainMergeKind fullMerge_ = TerrainMergeKind::None;
    // spline layer를 다시 만들라는 마지막 요청의 번호다(8.12.3절). 요청이 없으면 0이다.
    uint64 splineRequest_ = 0;
    // spline 메시를 다시 맞추라는 마지막 요청의 번호다(8.13.6절). 요청이 없으면 0이다.
    uint64 splineMeshRequest_ = 0;
    TerrainSelection selection_{TerrainAllocator()};
    uint64 serial_ = 0;
    uint64 componentsRevision_ = 0;
    uint64 layersRevision_ = 0;
    // 편집 번호다: 마지막 번호, 지형 전체에 적용되는 번호, component마다의 번호(7.8.4절).
    uint64 editRevision_ = 0;
    uint64 fullEditRevision_ = 0;
    HashMap<ObjectHandle, uint64> editRevisions_{TerrainAllocator()};
    // 렌더 자료 예약이다(3.10.3절): 모두 다시 만들 proxy, heightmap의 자기 영역만 갱신할 component,
    // weight를 다시 올릴 component(14.7.2절).
    Array<ObjectHandle> renderProxies_{TerrainAllocator()};
    HashSet<ObjectHandle> renderComponents_{TerrainAllocator()};
    HashSet<ObjectHandle> renderWeights_{TerrainAllocator()};
    // World 질의 묶음이다(2.7절 TN2c2b — 첫 질의 때 만들고 칸 테이블·편집 소스가 바뀌면 버린다).
    // 입력 번호마다 component handle, 병합 높이 사본 (CSQ + 1)²개, 구멍 칸 CSQ²개를 둔다. 질의
    // 객체가 사본 배열을 빌리므로 묶음을 만든 뒤에는 두 배열의 크기를 바꾸지 않는다(값만 고친다).
    Optional<TerrainHeightQuery> heightQuery_;
    Array<ObjectHandle> queryComponents_{TerrainAllocator()};
    HashMap<ObjectHandle, int32> queryIndices_{TerrainAllocator()};
    Array<uint16> queryHeights_{TerrainAllocator()};
    Array<uint8> queryHoles_{TerrainAllocator()};
    // 빌리지 못한 component를 빼고 만든 묶음이다(그 질의에만 쓰고 다음 질의가 다시 만든다).
    bool queryPartial_ = false;
    // 만들기가 실패했다(칸 테이블·편집 소스가 바뀌어 묶음을 버릴 때까지 다시 시도하지 않는다).
    bool queryFailed_ = false;
#endif
};

} // namespace rocks
