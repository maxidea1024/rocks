#pragma once

#include <Base/Types.h>

namespace rocks {

// 스킨 메시가 화면 크기로 pose 계산의 간격을 정하는 값이다(UE FAnimUpdateRateParameters,
// Docs/Design/AnimationBudget 6장). enableUpdateRateOptimizations를 켠 메시만 쓴다. 저장하지
// 않는다.
//
// 사용 예:
//   PoseUpdateRateParameters parameters;
//   parameters.usesLodIntervals = true;
//   parameters.lodIntervals[0] = 1;
//   parameters.lodIntervals[1] = 2;
//   parameters.lodIntervals[2] = 4;
//   parameters.lodIntervalCount = 3;
//   if (auto set = mesh.SetPoseUpdateRateParameters(parameters); !set) { ... }
struct PoseUpdateRateParameters {
    static constexpr uint32 MaxScreenSizes = 8;
    static constexpr uint32 MaxLodIntervals = 8;
    static constexpr int32 MaxInterval = 255;

    // 화면 크기의 문턱이다. 큰 값부터 screenSizeCount개를 쓴다. 화면 크기가 i번째보다 큰 첫 i에서
    // i + 1 Tick에 한 번 계산하고, 모두보다 작으면 screenSizeCount + 1 Tick에 한 번이다. 기본값은
    // UE의 0.24와 0.12(화면 반지름의 제곱)를 지름으로 바꾼 것이다.
    float screenSizes[MaxScreenSizes] = {0.98f, 0.69f};
    uint32 screenSizeCount = 2;

    // 화면 크기 대신 LOD마다 정한 간격을 쓴다(UE bShouldUseLodMap, LODToFrameSkipMap). UE는
    // 건너뛸 프레임 수를 적으므로 거기에 1을 더한 값이다. 표보다 큰 LOD는 마지막 값을 쓴다.
    bool usesLodIntervals = false;
    int32 lodIntervals[MaxLodIntervals] = {1};
    uint32 lodIntervalCount = 1;

    // 화면에 없는 메시의 간격이다(UE BaseNonRenderedUpdateRate).
    int32 offScreenInterval = 4;
    // 이보다 긴 간격은 보간하지 않는다. UE MaxEvalRateForInterpolation(4)은 그 값을 넣지 않는다.
    int32 maxInterpolatedInterval = 3;

    // 문턱이 유한하고 0 이상이며 큰 값부터이고, 간격이 1부터 MaxInterval까지인지다.
    ROCKS_WORLDINTEGRATION_API bool IsValid() const noexcept;
};

} // namespace rocks
