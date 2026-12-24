#pragma once

#include <Core/Containers/Array.h>
#include <Curves/CurveTypes.h>
#include <ToolElements/Curves/CurveKeyView.h>
#include <ToolElements/Distributions/DistributionSource.h>

namespace rocks::ui {

// 소스의 방식과 값을 모두 담은 사본이다. 방식을 바꿀 때 값을 옮기고, 실패하면 되돌리는 데 쓴다
// (Docs/Design/UiToolkit 53.12.7절 "방식 바꾸기" — UE MigrateDataFromModeChange).
struct DistributionSnapshot {
    explicit DistributionSnapshot(Allocator& allocator) noexcept
        : curves{Curve(allocator), Curve(allocator), Curve(allocator), Curve(allocator)} {
    }

    struct Curve {
        explicit Curve(Allocator& allocator) noexcept : keys(allocator) {
        }

        Array<CurveKeyView> keys;
        CurveExtrapolation before = CurveExtrapolation::Constant;
        CurveExtrapolation after = CurveExtrapolation::Constant;
    };

    // 소스의 지금 방식과 값을 담는다. 오류: 읽기 오류.
    Result<void> Read(DistributionSource& source) noexcept;
    // from의 값을 mode에 맞게 옮긴다. 오류: 할당 실패.
    Result<void> ConvertFrom(const DistributionSnapshot& from, const DistributionMode& mode,
                             uint32 channelCount) noexcept;
    // 소스의 방식과 값을 이 사본으로 바꾼다. Custom이면 방식만 바꾼다. 실패하면 일부만 바뀌었을 수
    // 있다.
    Result<void> Write(DistributionSource& source) const noexcept;

    DistributionMode mode;
    // 담긴 채널 수다.
    uint32 stored = 0;
    double values[DistributionEndCount][MaxDistributionChannels] = {};
    Curve curves[MaxDistributionChannels];
};

} // namespace rocks::ui
