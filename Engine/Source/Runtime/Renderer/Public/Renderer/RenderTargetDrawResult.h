#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <RenderData/RenderTargetDraw.h>

namespace rocks::render {

// 렌더 lane이 render target 그리기 요청 하나를 어디까지 했는지의 기록이다
// (Docs/Design/RenderTargetTexture 7.4절).
//
// 사용 예:
//   results.TryPushBack({request.number, error});        // pass를 그래프에 넣은 때
//   result.isRecorded = true;                            // pass가 실행된 때
//   lane.PostReadbackResult(blob, EncodeRenderTargetDrawTag(
//       RenderTargetDrawTagOf(request.number, result, executed)));   // 프레임을 끝낼 때
struct RenderTargetDrawResult {
    uint64 number = 0;
    // pass를 넣지 못했거나 실행이 실패한 까닭이다. isRecorded가 참이면 그린 다음에 실패한
    // 까닭(mip)이다.
    ErrorCode error = ErrorCode::None;
    // 그리는 명령을 장치 명령 목록에 적었다. 그래프가 뒤 pass에서 실패해도 적은 명령은 제출된다.
    bool isRecorded = false;
};

// 게임에 돌려줄 결과다. result는 이 요청의 기록이고 null이면 장면을 기록하지 못한 것이다.
// executed는 그래프가 끝까지 실행됐는가다. 다시 그려도 되는 요청만 NotReady다. 명령을 적은 요청은
// 그래프가 실패했어도 그려졌을 수 있어 다시 보내지 않는다(Additive를 두 번 그린다).
ROCKS_RENDERER_API RenderTargetDrawTag RenderTargetDrawTagOf(uint64 number,
                                                             const RenderTargetDrawResult* result,
                                                             bool executed) noexcept;

} // namespace rocks::render
