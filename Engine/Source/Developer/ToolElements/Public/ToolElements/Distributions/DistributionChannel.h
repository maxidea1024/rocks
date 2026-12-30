#pragma once

#include <Core/Math/Color.h>
#include <Localization/Text.h>

namespace rocks::ui {

// 채널 하나의 이름과 색이다(DistributionValueSource).
struct DistributionChannel {
    Text name;
    LinearColor color{1, 1, 1, 1};
};

} // namespace rocks::ui
