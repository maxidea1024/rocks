#pragma once

#include <Localization/Text.h>
#include <ToolElements/Distributions/DistributionMode.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 방식의 이름·설명·그림이다. single은 채널이 하나인 값인지다("Uniform"을 붙이지 않는다 — UE).
// Custom은 받지 않는다.
Text DistributionModeName(const DistributionMode& mode, bool single) noexcept;
Text DistributionModeDescription(const DistributionMode& mode, bool single) noexcept;
VectorImageKey DistributionModeIcon(const DistributionMode& mode) noexcept;

} // namespace rocks::ui
