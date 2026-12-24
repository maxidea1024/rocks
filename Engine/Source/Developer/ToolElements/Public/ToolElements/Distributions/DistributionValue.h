#pragma once

#include <Curves/TangentCurve.h>
#include <ToolElements/Distributions/DistributionEnd.h>
#include <ToolElements/Distributions/DistributionMode.h>
#include <ToolElements/Distributions/DistributionSource.h>

namespace rocks::ui {

// 방식 하나와 그 값이다(UE FNiagaraDistributionBase). 자기 형식이 없는 도구가 쓴다.
struct DistributionValue {
    explicit DistributionValue(Allocator& allocator) noexcept
        : curves{TangentCurve(allocator), TangentCurve(allocator), TangentCurve(allocator),
                 TangentCurve(allocator)} {
    }

    DistributionMode mode;
    // [끝][채널]이다. 상수는 첫 줄만 쓴다.
    double constants[DistributionEndCount][MaxDistributionChannels] = {};
    TangentCurve curves[MaxDistributionChannels];
};

} // namespace rocks::ui
