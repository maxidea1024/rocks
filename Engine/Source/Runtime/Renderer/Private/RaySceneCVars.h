#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

struct RaySceneSettings;

// 광선 추적 장면 설정(render.ray_scene.* — Docs/Design/RayScene 4.5절)을 등록한다
// (RegisterRendererSystemCVars가 부른다). 오류: context.Register의 오류.
Result<void> RegisterRaySceneCVars(config::ConfigContext& context) noexcept;

// 설정 값을 담는다. 등록 전이면 기본값이다.
RaySceneSettings RaySceneSettingsFromCVars() noexcept;

} // namespace rocks::render
