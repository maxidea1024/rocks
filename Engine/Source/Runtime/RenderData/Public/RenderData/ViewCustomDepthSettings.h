#pragma once

#include <Base/Types.h>

// view 하나의 custom depth 설정이다(Docs/Design/Renderer 51.9.5절 PP6b — CVar render.custom_depth*
// 값, UE r.CustomDepth·r.CustomDepth.Order·r.CustomDepthTemporalAAJitter). 렌더러는 view를 만들 때
// CVar를 읽지 않으므로 호스트가 render::FillViewCustomDepthSettings로 채운다. 기본값은 UE 기본이고
// 범위 밖은 ValidateViewDesc가 거부한다.
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewCustomDepthSettings(desc.customDepthSettings);
namespace rocks::render {

struct ViewCustomDepthSettings {
    // 0 끔, 1·2 깊이만, 3 깊이와 스텐실이다.
    int32 mode = 1;
    // base pass 앞(0)·뒤(1)이고, 2는 DBuffer decal을 쓰는 view만 앞이다.
    int32 order = 2;
    // 거짓이면 TAA를 쓰는 view에서 custom depth만 jitter 없이 그린다.
    bool temporalAaJitter = true;

    bool operator==(const ViewCustomDepthSettings&) const noexcept = default;
};

} // namespace rocks::render
