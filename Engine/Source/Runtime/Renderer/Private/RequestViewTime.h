#pragma once

#include <RendererShaders/RendererShaderParameters.h>

namespace rocks::render {

// view가 아니라 요청이 가져온 장면 시간으로 View 상수의 시간을 채운다(render target 그리기와 표면의
// 물리 재질). 이전 프레임의 게임 시간은 시간 배율이 든 간격을, 실시간은 배율을 뺀 간격을 뺀 값이다.
//
// 사용 예:
//   MakeRadiaCardViewConstants(view, size, 1.0f, MakeRequestViewTime(request), constants);
template <typename Request>
ViewConstants MakeRequestViewTime(const Request& request) noexcept {
    ViewConstants time;
    time.time = request.time;
    time.realTime = request.realTime;
    time.deltaTime = request.deltaTime;
    time.prevTime = request.time - request.deltaTime;
    time.prevRealTime = request.realTime - request.realDeltaTime;
    return time;
}

} // namespace rocks::render
