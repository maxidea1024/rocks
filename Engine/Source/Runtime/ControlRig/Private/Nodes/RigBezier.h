#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::rig_nodes {

// 점 넷으로 정하는 3차 곡선이다. points[1]과 points[2]는 처음과 끝의 조절점이다.
struct RigBezier {
    Vec3d points[4];

    // ratio는 0(처음)에서 1(끝)이다. 길이에 비례하지 않는다.
    Vec3d At(double ratio) const noexcept;

    // ratio에서 곡선이 가는 쪽이고 길이는 1이다. 조절점이 겹쳐 접선이 0이면 가까운 다른 점으로
    // 정한다. 네 점이 모두 겹치면 0이다.
    Vec3d DirectionAt(double ratio) const noexcept;
};

// 곡선을 잘게 나눠 길이를 잰 것이다. 길이로 곡선의 자리를 찾는다.
class RigBezierPath {
public:
    static constexpr int32 MinSamples = 4;
    static constexpr int32 MaxSamples = 64;

    // samples는 MinSamples에서 MaxSamples다.
    RigBezierPath(const RigBezier& curve, int32 samples) noexcept;

    Vec3d At(double ratio) const noexcept {
        return curve_.At(ratio);
    }

    Vec3d DirectionAt(double ratio) const noexcept {
        return curve_.DirectionAt(ratio);
    }

    int32 Samples() const noexcept {
        return samples_;
    }

    double Length() const noexcept {
        return distances_[samples_];
    }

    // 처음에서 distance만큼 간 자리의 ratio다. 0이면 정확히 0, Length()면 정확히 1이다.
    double RatioAt(double distance) const noexcept;

private:
    RigBezier curve_;
    int32 samples_ = MinSamples;
    double distances_[MaxSamples + 1] = {};
};

} // namespace rocks::rig_nodes
