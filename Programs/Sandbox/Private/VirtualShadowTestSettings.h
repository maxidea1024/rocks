#pragma once

#include <Renderer/VirtualShadowSettings.h>

namespace sandbox {

// 가상 그림자 시험의 출발 설정이다. 해상도를 치우치지 않아 단계와 mip을 손으로 셀 수 있고, 제품의
// 기본값(품질 묶음 quality.shadow)이 바뀌어도 시험의 장면은 그대로다.
//
// 사용 예:
//   render::VirtualShadowSettings settings = PlainVirtualShadowSettings();
//   settings.firstClipmapLevel = 8;
//   maps_.Begin(settings);
inline rocks::render::VirtualShadowSettings PlainVirtualShadowSettings() noexcept {
    rocks::render::VirtualShadowSettings settings;
    settings.maxPages = 2048;
    settings.directionalBias = {0.0f, 0.0f};
    settings.localBias = {0.0f, 1.0f};
    settings.directionalRays = {7, 8};
    settings.localRays = {7, 8};
    return settings;
}

} // namespace sandbox
