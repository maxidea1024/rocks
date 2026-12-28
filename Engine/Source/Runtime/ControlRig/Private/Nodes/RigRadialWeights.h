#pragma once

#include <Base/Types.h>
#include <ControlRig/RigRbfKernel.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 목표마다의 가까움으로 가중을 구한다(Docs/Design/ControlRig 14.4절).
namespace rocks::rig_nodes {

// 견줄 값 하나다. RigRadialMetric이 읽는 쪽에만 넣는다.
struct RigRadialPoint {
    Quatd rotation;
    Vec3d vector;
};

enum class RigRadialMetric : uint8 {
    // 회전 사이의 각(라디안)과 네 성분의 거리다. rotation을 읽는다.
    Rotation,
    RotationChord,
    // 단위 벡터 사이의 각(라디안)과 벡터의 거리다. vector를 읽는다.
    Direction,
    Straight,
    Manhattan
};

struct RigRadialShape {
    RigRadialMetric metric = RigRadialMetric::Rotation;
    RigRbfKernel kernel = RigRbfKernel::Gaussian;
    // 0보다 크다.
    double radius = 1.0;
};

// 두 값이 같으면 1이고 멀어지면 줄어든다.
double RadialCloseness(const RigRadialShape& shape, const RigRadialPoint& left,
                       const RigRadialPoint& right) noexcept;

// rotation이 단위 벡터 axis의 둘레로 돈 각을 평면의 방향으로 적은 것이다. 방향 사이의 각이 돈 각의
// 차이라, 한 바퀴를 넘는 자리에서 끊기지 않는다.
Vec3d TwistDirection(const Quatd& rotation, const Vec3d& axis) noexcept;

// 목표 위에서 그 목표만 1이고 나머지가 0이 되게 하는 계수를 구한다. coefficients와 work의 크기는
// 목표 수의 제곱이다. work의 내용은 바뀐다. 거짓이면 목표들이 거의 같아 풀 수 없는 것이다.
bool SolveRadialCoefficients(const RigRadialShape& shape, Span<const RigRadialPoint> targets,
                             Span<double> coefficients, Span<double> work) noexcept;

// input의 가중을 weights에 적는다. 0에서 1로 자른다. closeness는 목표 수만큼의 임시 자리다.
void ReadRadialWeights(const RigRadialShape& shape, Span<const RigRadialPoint> targets,
                       Span<const double> coefficients, const RigRadialPoint& input,
                       Span<double> closeness, Span<double> weights) noexcept;

} // namespace rocks::rig_nodes
