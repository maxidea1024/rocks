#pragma once

#include <Core/Containers/Array.h>
#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/TangentCurveSource.h>
#include <ToolElements/Distributions/DistributionValue.h>
#include <ToolElements/Distributions/DistributionValueSource.h>

// 곡선 탭 견본의 값이다(Docs/Design/UiToolkit 53.12.9절). 화면들이 빌리므로 화면보다 오래 산다.
namespace rocks::ui::gallery {

struct CurveSampleData {
    explicit CurveSampleData(Allocator& allocator) noexcept;
    CurveSampleData(const CurveSampleData&) = delete;
    CurveSampleData& operator=(const CurveSampleData&) = delete;

    // 키를 채운다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Fill() noexcept;

    // 자동 접선, 사용자 접선, 계단이다.
    TangentCurve sizeCurve;
    TangentCurve rotationCurve;
    TangentCurve stateCurve;
    TangentCurveSource size;
    TangentCurveSource rotation;
    TangentCurveSource state;

    // 그라데이션의 R·G·B·A다.
    TangentCurve gradientCurves[4];
    TangentCurveSource red;
    TangentCurveSource green;
    TangentCurveSource blue;
    TangentCurveSource alpha;

    DistributionChannel valueChannels[1];
    DistributionChannel axisChannels[3];
    DistributionChannel colorChannels[4];
    // 방식마다 하나씩 보이는 분포 값이다.
    DistributionValue lifetimeValue;
    DistributionValue velocityValue;
    DistributionValue scaleValue;
    DistributionValue tintValue;
    DistributionValueSource lifetime;
    DistributionValueSource velocity;
    DistributionValueSource scale;
    DistributionValueSource tint;
};

} // namespace rocks::ui::gallery
