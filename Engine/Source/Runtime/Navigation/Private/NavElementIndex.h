#pragma once

// nav element 색인이다(Docs/Design/Navigation 4.10절 NV4a3a — ND13, UE nav octree).
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <SpatialIndex/LooseOctree.h>

namespace rocks {

struct NavInstancedSurface;

} // namespace rocks

namespace rocks::navigation {

// 색인 요소가 navmesh에 내는 것이다(관여 형상·동적 장애물·NavModifierVolume 상자·
// NavMeshBoundsVolume 상자). None은 색인에 넣지 않는다.
enum class NavElementKind : uint8 {
    None,
    Geometry,
    Obstacle,
    ModifierVolume,
    Bounds,
    // off-mesh link 컴포넌트다(분류·이동 표지만 — 색인에 넣지 않고 link 표가 쥔다, 6.3.2절).
    Link,
    // NavRelevantComponent가 낸 area modifier다(2.7절 — 장애물과 같은 무리, 늘 다시 모은다).
    ComponentModifier,
};

// 색인이 쥔 요소 값이다. bounds는 navigation 입력(수집한 삼각형·modifier)의 월드 AABB이고,
// localBounds는 그 상자를 잴 때의 컴포넌트 공간 AABB(scale은 그때의 월드 scale)다 — Moved는 다시
// 모으지 않고 새 transform으로 localBounds를 옮긴다(4.10절 NV4a3a 리뷰 M1).
struct NavIndexedElement {
    Box<double> bounds;
    Box<double> localBounds;
    Vec3d scale;
    NavElementKind kind = NavElementKind::None;
    // localBounds가 있는지다(transform 역변환 실패면 없음 — Moved가 다시 모은다).
    bool hasLocalBounds = false;
    // 낸 modifier 가운데 agent 높이 포함이 있다(dirty 영역 UseAgentHeight — 2.7.2절).
    bool usesAgentHeight = false;
    // 모은 것이 있는지다. 메시를 아직 읽지 못한 형상은 컴포넌트 상자만 들고 거짓이다.
    bool hasContent = false;
    // 인스턴스마다 놓은 형상이다(13.2절). 있으면 tile을 모을 때 World에서 다시 모으지 않는다.
    SharedPtr<const NavInstancedSurface> instanced;
};

// 컴포넌트 handle → (월드 AABB, 종류)와 AABB 질의다. 프록시 사용자 값은 항목 자리 번호다.
//
// 사용 예:
//   NavElementIndex index;
//   if (!index.Activate()) { ... }                     // 비우고 켠다
//   NavIndexedElement element;
//   element.bounds = bounds;
//   element.kind = NavElementKind::Geometry;
//   (void)index.Set(component, element);
//   Array<ObjectHandle> found(NavigationAllocator());
//   (void)index.Query(tileBox, found);                 // handle 순
//
// 스레드: 게임 스레드 전용이다(질의도 변경 단계와 겹치지 않는다).
class ROCKS_NAVIGATION_API NavElementIndex {
public:
    NavElementIndex() noexcept;
    ~NavElementIndex();

    NavElementIndex(const NavElementIndex&) = delete;
    NavElementIndex& operator=(const NavElementIndex&) = delete;

    // 켜져 있는지다(Activate 뒤, Deactivate 전).
    bool IsActive() const noexcept {
        return active_;
    }

    usize Count() const noexcept {
        return lookup_.Count();
    }

    // 넣기, 빼기, 켜기, 끄기마다 오르는 번호다. 같으면 요소가 그대로다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 비우고 켠다(처음이면 LooseOctree를 만든다). 오류: LooseOctree::TryCreate 오류(OutOfMemory 등
    // — 꺼진 채).
    Result<void> Activate() noexcept;

    // 비우고 끈다.
    void Deactivate() noexcept;

    // handle의 요소다(없으면 nullptr). 다음 변경까지 유효하다.
    const NavIndexedElement* Find(ObjectHandle handle) const noexcept;

    // 요소마다 visit(ObjectHandle, const NavIndexedElement&)다. 순서는 정해지지 않는다. 도는 동안
    // 색인을 바꾸지 않는다.
    template <class Visit>
    void ForEach(Visit&& visit) const noexcept {
        lookup_.ForEach([&](const ObjectHandle& handle, const uint32& slot) noexcept {
            visit(handle, slots_[slot].element);
        });
    }

    // 요소를 넣거나 고친다(질의는 element.bounds). 오류(색인 그대로): NotReady(꺼짐),
    // InvalidArgument(유효하지 않은 bounds, kind None), CapacityExceeded·Overflow·OutOfMemory
    // (LooseOctree·배열).
    Result<void> Set(ObjectHandle handle, const NavIndexedElement& element) noexcept;

    // 요소를 뺀다. 있었으면 참이다.
    bool Remove(ObjectHandle handle) noexcept;

    // box와 겹치는(닿음 포함) 요소 handle을 ObjectHandleLess 순서로 out 뒤에 더한다. 오류:
    // NotReady(꺼짐), InvalidArgument(유효하지 않은 상자), OutOfMemory(out은 그대로).
    Result<void> Query(const Box<double>& box, Array<ObjectHandle>& out) const noexcept;

    // LooseOctree 유지보수를 작업 수 예산 안에서 한다(검색 결과는 하지 않아도 정확하다).
    void Maintain() noexcept;

private:
    struct Slot {
        ObjectHandle handle;
        NavIndexedElement element;
        spatial::SpatialProxyHandle proxy;
    };

    Optional<spatial::LooseOctree> octree_;
    Array<Slot> slots_;
    Array<uint32> freeSlots_;
    HashMap<ObjectHandle, uint32> lookup_;
    uint64 revision_ = 0;
    bool active_ = false;
};

} // namespace rocks::navigation
