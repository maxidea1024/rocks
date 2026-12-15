#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainWorldSubsystem;

// 같은 지형 GUID의 proxy·component 색인이다(Docs/Design/Terrain 2.7절 TN2c1 — UE ULandscapeInfo,
// L/Private/Landscape.cpp:6570–7130). World 안에만 있고 저장하지 않는다. 주인(Terrain — 없을 수
// 있다: region만 로드된 경우), sectionBase 순 region 목록, 칸 키(sectionBase / componentSizeQuads)
// → TerrainComponent 표, 칸 범위를 갖는다. 크기 셋과 LOD 그룹 키는 처음 등록된 proxy가 정한다.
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
// 수명: subsystem이 소유하고 마지막 proxy 해제나 World 종료 때 사라진다. 포인터를 등록·해제를
// 넘어 들고 있지 않는다(GUID로 다시 찾는다). 스레드: World의 게임 스레드 전용이다.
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
    // LandscapeProxySortPredicate — 같은 자리는 먼저 온 것이 앞). index는 RegionCount()보다 작아야
    // 한다(계약).
    usize RegionCount() const noexcept {
        return regions_.Size();
    }

    ObjectHandle RegionAt(usize index) const noexcept {
        return regions_[index].proxy;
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

    // LOD 그룹 키다(0은 그룹 없음 — TND16). 주인의 값이 바뀌면 subsystem이 고친다.
    uint32 LodGroupKey() const noexcept {
        return lodGroupKey_;
    }

    // 칸 키의 component handle이다. 없으면 null이다. O(1).
    ObjectHandle FindComponent(IntVec2 key) const noexcept;

    usize ComponentCount() const noexcept {
        return components_.Count();
    }

    // 칸 키의 최소·최대(양 끝 포함 — UE XYComponentBounds)다. component가 없으면 거짓이고 out은
    // 그대로다.
    bool ComponentBounds(IntVec2& minimum, IntVec2& maximum) const noexcept;

    // 표의 component를 칸 키 행 우선 순서(y 먼저, 그다음 x — TerrainComponentGrid와 같은 규칙)로
    // out에 담는다(먼저 비운다). 할당 실패는 OutOfMemory(out은 빈다).
    Result<void> ComponentsInRowMajorOrder(Array<ObjectHandle>& out) const noexcept;

private:
    friend class TerrainWorldSubsystem;

    struct RegionEntry {
        ObjectHandle proxy{};
        IntVec2 sectionBase{};
    };

    struct ComponentEntry {
        ObjectHandle component{};
        ObjectHandle proxy{};
    };

    static uint64 PackKey(IntVec2 key) noexcept;
    static IntVec2 UnpackKey(uint64 packed) noexcept;
    void RecomputeBounds() noexcept;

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
    bool hasBounds_ = false;
    IntVec2 boundsMin_{};
    IntVec2 boundsMax_{};
};

} // namespace rocks
