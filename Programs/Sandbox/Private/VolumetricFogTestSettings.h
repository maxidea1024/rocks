#pragma once

#include <Renderer/VolumetricFogGrid.h>

namespace sandbox {

// 볼륨 안개를 그려 CPU 참조와 견주는 장면의 격자다(16화소, 64장). 제품의 기본값(품질 묶음
// quality.shadow)보다 성기다. 기본값이 바뀌어도 장면과 걸리는 시간은 그대로다.
//
// 사용 예:
//   render::RendererDesc desc;
//   desc.volumetricFog = TestVolumetricFogSettings();
//   desc.volumetricFog.jitter = false;
inline rocks::render::VolumetricFogSettings TestVolumetricFogSettings() noexcept {
    rocks::render::VolumetricFogSettings settings;
    settings.gridPixelSize = 16;
    settings.gridSizeZ = 64;
    return settings;
}

} // namespace sandbox
