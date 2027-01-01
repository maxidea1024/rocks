#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/VirtualShadowCasters.h>

namespace rocks::render {

class VirtualShadowMapList;
struct RenderViewResult;

// 광원 하나가 그릴 것이다.
struct PolyteVirtualShadowLight {
    // VirtualShadowMapList::Add가 준 번호다.
    uint32 light = 0;
    // 인스턴스의 그리기 거리를 재는 화면이다(ShadowInstanceDistanceViews의 결과).
    Span<const RenderViewResult> cameras;
    // VirtualShadowCasters::Polyte의 결과다.
    Span<const VirtualShadowCaster> casters;
};

// 광원들을 culling의 view 번호가 모자라지 않게 나눈 묶음이다. 한 묶음의 view와 후보다.
//
// 사용 예:
//   PolyteVirtualShadowBatch batch(allocator);
//   for (usize next = 0; next < lights.Size();) {
//       auto built = batch.Build(maps, lights, next);   // next를 다음 묶음의 첫 광원으로 옮긴다
//       ... batch.Views()와 batch.Candidates()로 그린다 ...
//   }
class PolyteVirtualShadowBatch {
public:
    explicit PolyteVirtualShadowBatch(Allocator& allocator) noexcept
        : views_(allocator), candidates_(allocator) {
    }

    // lights의 next부터 view 번호가 허락하는 만큼 담는다. 그릴 것이 없는 광원은 건너뛴다. 돌아올 때
    // next는 lights의 끝이거나 그릴 것이 있는 광원을 가리킨다. 오류: 할당 실패.
    ROCKS_RENDERER_API Result<void> Build(const VirtualShadowMapList& maps,
                                          Span<const PolyteVirtualShadowLight> lights,
                                          usize& next) noexcept;

    Span<const PolyteCullView> Views() const noexcept {
        return views_.View();
    }

    Span<const PolyteMapCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

private:
    Array<PolyteCullView> views_;
    Array<PolyteMapCandidate> candidates_;
};

} // namespace rocks::render
