#pragma once

#include <Core/Math/Quaternion.h>

namespace rocks::rig_nodes {

// 회전들의 가중 평균이다. 부호만 다른 사원수는 같은 회전으로 보고, 더하는 차례는 결과를 바꾸지
// 않는다. 가중이 0인 회전도 마찬가지다.
//
// 부호를 어느 회전에 맞춰 더하면, 결과에서 먼 회전이 부호를 정하는 순간 가까운 회전들이 서로를
// 지운다. 그래서 가중 × q × qᵀ의 합에서 고윳값이 가장 큰 방향을 고른다.
class RigRotationMean {
public:
    // rotation의 길이는 1이어야 한다.
    void Add(const Quatd& rotation, double weight) noexcept;

    // 평균이 정해지지 않으면(반대쪽 회전이 같은 가중으로 맞섬) 가중이 가장 큰 회전이다. 더한 것이
    // 없으면 항등이다.
    Quatd Result() const noexcept;

private:
    // 위쪽 삼각만 채운다.
    double sums_[4][4] = {};
    Quatd heaviest_;
    double most_ = 0.0;
};

} // namespace rocks::rig_nodes
