#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>

// 관절이 이어진 사슬을 앞뒤로 당겨 푸는 되풀이다(FABRIK). 팔다리와 사슬의 풀이가 함께 쓴다.
namespace rocks::ik_detail {

struct ReachChainOptions {
    // 끝이 목표에 이만큼 가까우면 그만 푼다.
    double precision = 0.0;
    int32 maxIterations = 1;
    // 끝을 옮길 때 다른 관절을 지나치지 않게 한다. stepAlpha는 가장 가까운 관절까지의 거리에
    // 곱한다.
    bool limitsStep = false;
    double stepAlpha = 1.0;
    // 멀리 있으면 앞뒤로 당긴 결과의 평균을 쓴다. limitsStep일 때만 뜻이 있다.
    bool averagesPull = false;
    // 풀기 전에 사슬을 통째로 목표 쪽으로 옮기는 정도다(0–1).
    double pullDistribution = 0.0;
    // 이웃한 두 마디가 minimumAngle(라디안)보다 좁게 접히지 않게 한다.
    bool limitsRotation = false;
    double minimumAngle = 0.0;
};

struct ReachChainWork {
    // 앞 관절까지의 길이다(0번은 0).
    Span<const double> lengths;
    // 길이를 맞춘 사슬이다. 관절의 수만큼 있어야 한다.
    Span<Vec3d> settled;
    // averagesPull일 때만 쓴다.
    Span<Vec3d> forward;
    Span<Vec3d> backward;
    // limitsRotation일 때만 쓴다.
    Span<Vec3d> planes;
};

// 관절을 옮겨 끝을 goal에 가져간다. 첫 관절은 제자리에 있고 마디의 길이를 지킨다. 관절은 둘
// 이상이어야 한다. 직선에 놓인 사슬은 굽지 않으므로 먼저 굽혀 두어야 한다(IkChainBend.h).
void SolveReachChain(Span<Vec3d> joints, const Vec3d& goal, const ReachChainOptions& options,
                     const ReachChainWork& work) noexcept;

} // namespace rocks::ik_detail
