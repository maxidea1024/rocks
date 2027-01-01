#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowChange.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowSceneState.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

namespace rocks::render {

// 한 프레임이 GPU에 올리는 무효화의 수다. 넘으면 상자를 보지 않고 맵 전체를 버린다.
inline constexpr usize VirtualShadowMaxInvalidations = 65536;

// 상자 하나가 광원 하나의 맵에서 버릴 것이다(Docs/Design/VirtualShadows 9.3절). GPU가 상자를 맵마다
// 투영해 덮는 페이지를 찾는다.
struct VirtualShadowInvalidation {
    // 중심과 반폭(cm)이다.
    Vec3d center;
    Vec3 extent;
    // 첫 맵 번호와, 그 맵부터 센 맵의 bit다.
    uint32 firstMap = 0;
    uint32 maps = 0;
    // 거짓이면 동적 층만 버린다.
    bool touchesStatic = false;
    // 상자를 보지 않고 맵 전체를 버린다.
    bool wholeMaps = false;

    bool operator==(const VirtualShadowInvalidation&) const noexcept = default;
};

// 맵 목록의 광원 하나다.
struct VirtualShadowInvalidationLight {
    uint32 firstMap = 0;
    uint32 mapCount = 0;
    // 방향광이면 이 맵들을 쓰는 화면의 칸(VirtualShadowSceneState::SlotOf)이다.
    uint32 viewSlot = NoVirtualShadowViewSlot;
    // 물체의 변화를 미루는 광원이다(VirtualShadowMapList::IsFrozen).
    bool frozen = false;
    // 미룬 것을 이번에 그리는 광원이다(VirtualShadowMapList::Redraws). 상자를 보지 않고 모두
    // 버린다.
    bool redraws = false;
};

// changes를 닿을 수 있는 광원마다 하나씩 out 끝에 더한다. 받는 곳 mask를 쓰는 단계의 화소 페이지는
// 매 프레임 다시 그리므로, 동적 층만 닿는 상자는 그런 단계 가운데 거친 페이지가 있는 것에만 보낸다.
// 수가 VirtualShadowMaxInvalidations를 넘으면 광원마다 맵 전체를 버리는 것 하나로 줄인다. 동적 층만
// 닿는 것이 넘치면 동적 층만 그렇게 한다.
//
// 변화를 미루는 광원(frozen)에는 빠진 물체를 채우는 상자(fillsHole)만 보낸다. 나머지 상자가 닿거나
// 목록이 넘쳤으면 lights에서의 그 광원의 번호를 deferred 끝에 더한다(오름차순). 부르는 쪽이
// VirtualShadowMapList::Defer로 넘긴다. 목록이 넘쳤고 빠진 물체를 채우는 상자가 하나라도 있으면
// 미루는 광원도 모두 버린다.
//
// 오류: 할당 실패면 OutOfMemory다(out과 deferred는 정해지지 않는다).
//
// 사용 예(프레임마다, VirtualShadowSceneState::Update 뒤):
//   invalidations.Clear();
//   auto added = AppendVirtualShadowInvalidations(maps.Maps(), lights.View(), state.Changes(),
//                                                 scheduler, invalidations, deferred);
ROCKS_RENDERER_API Result<void> AppendVirtualShadowInvalidations(
    Span<const VirtualShadowMap> maps, Span<const VirtualShadowInvalidationLight> lights,
    Span<const VirtualShadowChange> changes, WorkerScheduler& scheduler,
    Array<VirtualShadowInvalidation>& out, Array<uint32>& deferred) noexcept;

} // namespace rocks::render
