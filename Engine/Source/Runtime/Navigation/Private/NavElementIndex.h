#pragma once

// nav element 색인이다(Docs/Design/Navigation 4.10절 NV4a3a — ND13, UE nav octree).
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <SpatialIndex/LooseOctree.h>

namespace rocks::navigation {

// 색인 요소가 navmesh에 내는 것이다(관여 형상·동적 장애물·NavModifierVolume 상자·
// NavMeshBoundsVolume 상자). None은 색인에 넣지 않는다.
enum class NavElementKind : uint8 {
    None,
    Geometry,
    Obstacle,
    ModifierVolume,
    Bounds,
};

// 색인이 쥔 요소 값이다.
struct NavIndexedElement {
    Box<double> bounds;
    NavElementKind kind = NavElementKind::None;
};

// 컴포넌트 handle → (월드 AABB, 종류)와 AABB 질의다. 프록시 사용자 값은 항목 자리 번호다.
//
// 사용 예:
//   NavElementIndex index;
//   if (!index.Activate()) { ... }                     // 비우고 켠다
//   (void)index.Set(component, bounds, NavElementKind::Geometry);
//   Array<ObjectHandle> found(NavigationAllocator());
//   (void)index.Query(tileBox, found);                 // handle 순
//
// 스레드: 게임 스레드 전용이다(질의도 변경 단계와 겹치지 않는다).
class NavElementIndex {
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

    // 비우고 켠다(처음이면 LooseOctree를 만든다). 오류: LooseOctree::TryCreate 오류(OutOfMemory 등
    // — 꺼진 채).
    Result<void> Activate() noexcept;

    // 비우고 끈다.
    void Deactivate() noexcept;

    // handle의 요소다(없으면 nullptr). 다음 변경까지 유효하다.
    const NavIndexedElement* Find(ObjectHandle handle) const noexcept;

    // 요소를 넣거나 고친다. 오류(색인 그대로): NotReady(꺼짐), InvalidArgument(유효하지 않은 상자,
    // kind None), CapacityExceeded·Overflow·OutOfMemory(LooseOctree·배열).
    Result<void> Set(ObjectHandle handle, const Box<double>& bounds, NavElementKind kind) noexcept;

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
    bool active_ = false;
};

} // namespace rocks::navigation
