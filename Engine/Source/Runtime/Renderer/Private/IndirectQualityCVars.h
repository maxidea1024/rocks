#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

// 품질 묶음 quality.global_illumination과 quality.reflections(Docs/Design/Renderer 37.5q절)를
// 등록한다(RegisterRendererSystemCVars가 부른다). 항목 변수는 같은 context에 따로 등록한다.
// 오류: context.Register의 오류.
Result<void> RegisterIndirectQualityCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
