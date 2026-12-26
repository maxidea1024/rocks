#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderTargetDraw.h>

// render target 그리기가 번호 순서를 지키게 하는, 장면마다의 막힌 번호다
// (Docs/Design/RenderTargetTexture 7.4절). 한 요청이 NotReady로 돌아가면 게임이 그 결과를 받기 전에
// 보낸 뒤 번호가 다음 packet들에 이미 실려 있을 수 있다. 그 번호를 먼저 그리면 순서가 바뀐다.
//
// 사용 예(렌더 lane):
//   const uint64 blocked = order.Blocked(scene, packet.targetDraws);
//   for (const RenderTargetDrawRequest& request : packet.targetDraws.requests) {
//       if (request.number > blocked) { ... NotReady ... }
//   }
//   ...
//   order.Finish(scene, packet.targetDraws, firstNotReady);   // 프레임을 끝낼 때 한 번
namespace rocks::render {

class ROCKS_RENDERER_API RenderTargetDrawOrder {
public:
    // 막힌 번호가 없다는 값이다. 어느 번호보다도 크다.
    static constexpr uint64 NotBlocked = RenderTargetDrawNumberLimit;

    explicit RenderTargetDrawOrder(Allocator& allocator) noexcept;

    // 이 packet에서 그려도 되는 가장 큰 번호다. 막힌 번호가 packet에 다시 왔거나 취소됐으면
    // NotBlocked다.
    uint64 Blocked(RenderSceneId scene, const RenderTargetDrawList& packet) const noexcept;
    // 장면의 packet 하나를 끝냈다. firstNotReady는 NotReady로 돌려주는 가장 작은 번호다(없으면
    // NotBlocked).
    void Finish(RenderSceneId scene, const RenderTargetDrawList& packet,
                uint64 firstNotReady) noexcept;
    void Remove(RenderSceneId scene) noexcept;

private:
    struct Entry {
        RenderSceneId scene;
        uint64 number = 0;
    };

    Array<Entry> entries_;
};

} // namespace rocks::render
