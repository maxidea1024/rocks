#pragma once

#include "RigPointCurve.h"

#include <Base/Types.h>
#include <ControlRig/RigSplineFrames.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks::rig_nodes {

// 조절점의 곡선을 스플라인의 표본으로 자른다(Docs/Design/ControlRig 15.3절). 아래의 차례로 부른다:
// Place, 필요하면 LimitLength, Turn.
struct RigSplineBuilder {
    static constexpr uint32 MaxPoints = 256;
    static constexpr uint32 MaxSamples = 4097;

    RigPointCurve curve;
    uint32 samplesPerSegment = 1;
    // 길이는 둘 다 SampleCount()다. slopes는 표본에서 곡선이 가는 쪽이고 길이가 1이다.
    Span<Transform3d> samples;
    Span<Vec3d> slopes;

    uint32 SampleCount() const noexcept {
        return curve.SegmentCount() * samplesPerSegment + 1;
    }

    // 자리와 slopes를 채우고, 회전과 크기는 조절점의 것을 섞어 둔다.
    void Place() noexcept;

    // 표본의 간격을 rest로 만든 곡선의 간격의 compression배에서 stretch배로 자른다. 0이거나 음수면
    // 그쪽은 제한이 없다. rest의 길이는 조절점의 수와 같다.
    void LimitLength(Span<const Transform3d> rest, double compression, double stretch) noexcept;

    // 표본의 X축을 slopes로 돌린다.
    void Turn(RigSplineFrames frames) noexcept;

private:
    struct Spot {
        uint32 segment = 0;
        double part = 0.0;
    };

    Spot SpotOf(usize sample) const noexcept;
    void FillSlopes() noexcept;
    void CarryFrames() noexcept;
    // 닫힌 곡선의 마지막 표본을 첫 표본과 같게 한다.
    void CloseSeam() noexcept;
};

} // namespace rocks::rig_nodes
