#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 지형 하나에서 꺼낸 렌더 자료 예약 묶음이다(Docs/Design/Terrain 3.10.3절 —
// TerrainWorldSubsystem::TakeRenderRequests). 처리는 TerrainTools TerrainWorldRenderData가 한다.
//
// - proxies: heightmap과 weightmap을 모두 다시 만들 proxy(등록 순).
// - components: heightmap의 자기 영역만 갱신할 component(칸 키 행 우선 — y 다음 x).
// - weightComponents: weight를 다시 올릴 component(같은 순서 — 14.7.2절).
//
// 두 component 목록에는 proxies에 든 proxy의 component가 없다.
//
// 사용 예:
//   TerrainRenderRequests requests;
//   if (subsystem->TakeRenderRequests(guid, requests) && !requests.IsEmpty()) { ... }
//
// 에디터 데이터 빌드에만 있다. handle은 꺼낸 뒤 파괴될 수 있다(처리하는 쪽이 빌릴 때 확인한다).
struct TerrainRenderRequests {
    bool IsEmpty() const noexcept {
        return proxies.IsEmpty() && components.IsEmpty() && weightComponents.IsEmpty();
    }

    Array<ObjectHandle> proxies{TerrainAllocator()};
    Array<ObjectHandle> components{TerrainAllocator()};
    Array<ObjectHandle> weightComponents{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
