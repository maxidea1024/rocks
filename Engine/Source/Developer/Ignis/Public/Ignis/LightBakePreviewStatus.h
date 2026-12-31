#pragma once

#include <Core/Error.h>
#include <Ignis/LightBakePreviewState.h>

namespace rocks {

// 굽는 중의 미리보기의 상태다(LightBakeSession::PreviewStatus). 마지막 Update 때의 값이다.
//
// 예: 진행 알림의 글자
//   if (status.state == LightBakePreviewState::Preparing) { ... "Preparing preview" ... }
struct LightBakePreviewStatus {
    friend constexpr bool operator==(const LightBakePreviewStatus&,
                                     const LightBakePreviewStatus&) noexcept = default;

    LightBakePreviewState state = LightBakePreviewState::Off;
    // Stopped인 까닭이다: 그림이 상한을 넘음(CapacityExceeded, render.lightmap_preview.max_mib),
    // 메모리 부족, 텍스처를 만들지 못함 등. worker가 멈췄거나 World가 바뀌었으면 None이다. worker의
    // 까닭은 굽기가 끝난 뒤 진단(IGN045)에 있다.
    ErrorCode error = ErrorCode::None;
    // 지금 화면이 미리보기를 쓴다.
    bool isShown = false;
    // 굽지 않는 광원이 닿아 굽지 않은 것으로 그리는 라이트맵의 수다.
    uint32 blockedEntries = 0;
};

} // namespace rocks
