#pragma once

#include <Base/Types.h>

// view 하나의 convolution bloom 품질이다(Docs/Design/Renderer 51.8.11절 PP5c — CVar
// render.bloom.screen_percentage·cache_kernel 값). 렌더러는 view를 만들 때 CVar를 읽지 않으므로
// 호스트가 render::FillViewBloomSettings로 채운다. 범위는 같은 이름 CVar 범위다(ValidateViewDesc가
// 거부한다).
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewBloomSettings(desc.bloomSettings);
namespace rocks::render {

struct ViewBloomSettings {
    // bloom을 만드는 해상도(render 크기의 %)다.
    float screenPercentage = 100.0f;
    // 커널의 스펙트럼을 다음 프레임에 다시 쓴다.
    bool cacheKernel = true;

    bool operator==(const ViewBloomSettings&) const noexcept = default;
};

} // namespace rocks::render
