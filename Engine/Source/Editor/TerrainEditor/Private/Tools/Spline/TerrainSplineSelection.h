#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// Splines 도구가 고른 점과 segment다(Docs/Design/Terrain 8.12.5절 — UE ULandscapeSplineSelection).
// 한 지형의 것만 든다. 순서는 고른 순서고, 첫 점이 gizmo의 자리다. 없어진 객체가 들어 있을 수
// 있다: 도구가 화면을 맞출 때 DropGone으로 뺀다.
//
// 사용 예:
//   TerrainSplineSelection next;
//   next.terrain = terrainGuid;
//   (void)next.points.TryPushBack(point);
//
// 이동 전용이고 복사는 TryCopyFrom이다.
struct TerrainSplineSelection {
    // 고른 것이 없으면 뜻이 없다.
    Guid terrain{};
    Array<ObjectHandle> points{TerrainAllocator()};
    Array<ObjectHandle> segments{TerrainAllocator()};

    bool IsEmpty() const noexcept {
        return points.IsEmpty() && segments.IsEmpty();
    }

    // 점이나 segment를 골랐는지다.
    bool Contains(ObjectHandle object) const noexcept {
        return points.Contains(object) || segments.Contains(object);
    }

    // objects를 모두 골랐는지다. 많아도 빠르다. 오류: 할당 실패.
    Result<bool> ContainsAll(Span<const ObjectHandle> objects) const noexcept;

    // 같은 것을 같은 순서로 골랐는지다. 둘 다 비었으면 지형을 보지 않는다.
    bool IsSame(const TerrainSplineSelection& other) const noexcept;

    void Clear() noexcept;

    // other를 복사한다. 오류: 할당 실패(바뀌지 않는다).
    Result<void> TryCopyFrom(const TerrainSplineSelection& other) noexcept;

    // 점, segment의 차례로 out에 담는다(먼저 비운다). 오류: 할당 실패.
    Result<void> CollectObjects(Array<ObjectHandle>& out) const noexcept;

    // 지금 있는 점들(livePoints)과 segment들(liveSegments)에 없는 것을 뺀다. 뺐으면 참이다. 오류:
    // 할당 실패(바뀌지 않는다).
    Result<bool> DropGone(Span<const ObjectHandle> livePoints,
                          Span<const ObjectHandle> liveSegments) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
