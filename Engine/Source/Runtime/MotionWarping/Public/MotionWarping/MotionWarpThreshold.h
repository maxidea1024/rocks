#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <MotionWarping/MotionWarpComparison.h>
#include <MotionWarping/MotionWarpMeasure.h>
#include <MotionWarping/MotionWarpViewpoint.h>

namespace rocks {

// 목표의 규칙에 든 조건 하나의 문턱이다(Docs/Design/MotionWarping 2.4절).
struct MotionWarpThreshold {
    MotionWarpMeasure measure = MotionWarpMeasure::Distance;
    MotionWarpComparison comparison = MotionWarpComparison::Greater;
    // cm 또는 도다.
    double value = 0.0;
    // 맞은 뒤에는 이만큼 더 되돌아가야 풀린다. 문턱에서 맞았다 풀렸다 하지 않게 한다.
    double margin = 0.0;
};

// 쓸 수 있는 문턱인지다. 음수이거나 유한하지 않거나, 각이 180도를 넘거나, 맞은 뒤에 풀릴 수 없는
// margin이면 거짓이다.
ROCKS_MOTIONWARPING_API bool
IsUsableMotionWarpThreshold(const MotionWarpThreshold& threshold) noexcept;

// from에서 to를 잰다. 각은 방향을 정할 수 없으면(1cm보다 가깝거나, 수평각에서 앞 방향이 바로 위)
// 비어 있다. 같은 입력이면 언제나 같은 값이다.
ROCKS_MOTIONWARPING_API Optional<double> MeasureMotionWarp(MotionWarpMeasure measure,
                                                           const MotionWarpViewpoint& from,
                                                           const Vec3d& to) noexcept;

// 문턱을 넘었는지다. 잴 수 없으면 거짓이다. wasMet은 앞 진행에서 맞았는지이고, 참이면 margin을
// 쓴다.
//
// 사용 예(3m를 넘으면 멈추고 2.8m 안으로 돌아오면 푼다):
//   const MotionWarpThreshold far{.value = 300.0, .margin = 20.0};
//   isHeld = MeetsMotionWarpThreshold(far, viewpoint, opponent, isHeld);
ROCKS_MOTIONWARPING_API bool MeetsMotionWarpThreshold(const MotionWarpThreshold& threshold,
                                                      const MotionWarpViewpoint& from,
                                                      const Vec3d& to, bool wasMet) noexcept;

} // namespace rocks
