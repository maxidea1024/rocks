#pragma once

#include <Base/Types.h>

namespace rocks {

// 식생 콘솔 변수의 값이다(Docs/Design/Foliage 8.7절 — UE foliage.*). 기본값은 변수의 기본값과 같다.
struct FoliageConsoleValues {
    // foliage.density_scale이다(0–1). 종류의 enableDensityScaling이 참일 때 이 비율만 남긴다.
    float densityScale = 1.0f;
    // foliage.cull_distance_scale이다(0–1). 종류의 enableCullDistanceScaling이 참일 때 곱한다.
    float cullDistanceScale = 1.0f;
    // foliage.discard_on_load다. 참이면 게임이 enableDiscardOnLoad인 종류를 만들지 않는다.
    bool discardOnLoad = false;
    // foliage.max_instances_per_frame이다. 충돌이 없는 식생을 한 프레임에 이만큼까지 만든다.
    int32 maxInstancesPerFrame = 65536;
    // foliage.off_ground_threshold(cm)다. 식생 모드가 이보다 바닥에서 떨어진 식생을 틀린 것으로
    // 본다.
    float offGroundThreshold = 5.0f;

    // 지금 스레드에 묶인 설정 snapshot의 값이다. 콘솔 변수를 등록하지 않았으면 Fatal이다.
    // 예: const FoliageConsoleValues console = FoliageConsoleValues::Current();
    ROCKS_FOLIAGE_API static FoliageConsoleValues Current() noexcept;

    friend bool operator==(const FoliageConsoleValues&,
                           const FoliageConsoleValues&) noexcept = default;
};

} // namespace rocks
