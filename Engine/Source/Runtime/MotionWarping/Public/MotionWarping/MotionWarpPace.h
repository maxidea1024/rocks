#pragma once

#include <Animation/Composition/BlendEasing.h>
#include <Curves/TangentCurve.h>
#include <MotionWarping/MotionWarpPaceSource.h>

namespace rocks {

// 구간이 목표와의 오차를 언제 고칠지다(Docs/Design/MotionWarping 3.8절). 두 비율은 맞추기 시작한
// 자리부터 구간의 끝까지에서 잰다.
//
// 사용 예(옆으로 어긋난 것을 구간의 앞 절반에서 다 고친다):
//   settings.separatesSideways = true;
//   settings.sidewaysPace.endRatio = 0.5f;
ROCKS_STRUCT()
struct MotionWarpPace {
    ROCKS_GENERATED_BODY()

    explicit MotionWarpPace(Allocator& allocator) noexcept : curve(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Pace",
                   Help = "What the correction follows. Automatic follows the motion of the "
                          "animation when it moves far enough and the easing otherwise.")
    MotionWarpPaceSource source = MotionWarpPaceSource::Automatic;
    // source가 Easing이거나, Automatic이 애니메이션을 따라갈 수 없을 때의 곡선이다.
    ROCKS_PROPERTY(Edit, Category = "Pace",
                   ShowIf = "source == MotionWarpPaceSource::Automatic || "
                            "source == MotionWarpPaceSource::Easing")
    BlendEasing easing = BlendEasing::Hermite;
    // easing이 Custom일 때의 커브다. 키가 있고 마지막 값이 1이어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Pace",
                   ShowIf = "easing == BlendEasing::Custom && "
                            "(source == MotionWarpPaceSource::Automatic || "
                            "source == MotionWarpPaceSource::Easing)")
    TangentCurve curve;
    // 이 비율까지는 고치지 않는다. endRatio보다 클 수 없다.
    ROCKS_PROPERTY(Edit, Category = "Pace", Min = 0, Max = 1,
                   ShowIf = "source != MotionWarpPaceSource::None",
                   Help = "Share of the window before the correction starts.")
    float startRatio = 0.0f;
    // 이 비율에서 다 고친다. startRatio와 같으면 한 번에 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Pace", Min = 0, Max = 1,
                   ShowIf = "source != MotionWarpPaceSource::None",
                   Help = "Share of the window in which the correction finishes.")
    float endRatio = 1.0f;
};

} // namespace rocks
