#pragma once

#include <ToolElements/Distributions/DistributionForm.h>
#include <ToolElements/Distributions/DistributionLayout.h>

namespace rocks::ui {

// 값을 정하는 방식 하나다(UE ENiagaraDistributionEditorMode).
struct DistributionMode {
    DistributionForm form = DistributionForm::Constant;
    // Custom이면 쓰지 않는다(Uniform으로 둔다).
    DistributionLayout layout = DistributionLayout::Uniform;
    // Custom일 때 도메인이 정한 번호다. 다른 형태면 0이다.
    uint32 custom = 0;

    bool operator==(const DistributionMode&) const noexcept = default;
};

} // namespace rocks::ui
