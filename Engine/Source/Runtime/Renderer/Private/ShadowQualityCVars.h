#pragma once

#include <Core/Result.h>

namespace rocks::config {
class ConfigContext;
}

namespace rocks::render {

// 품질 묶음 quality.shadow(Docs/Design/VirtualShadows 13.5절)를
// 등록한다(RegisterRendererSystemCVars가 부른다). 그림자 atlas, 가상 그림자, 볼륨 안개의 변수를
// 등급마다 정한다. 항목 변수는 같은 context에 따로 등록한다. 오류: context.Register의 오류.
Result<void> RegisterShadowQualityCVars(config::ConfigContext& context) noexcept;

} // namespace rocks::render
