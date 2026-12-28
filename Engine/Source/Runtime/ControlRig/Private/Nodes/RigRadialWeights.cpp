#include "RigRadialWeights.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

// 이보다 나쁜 행렬은 풀지 않는다. 답의 어긋남이 이 수와 double의 반올림을 곱한 만큼이다.
constexpr double MaxCondition = 1.0e8;

double DistanceOf(RigRadialMetric metric, const RigRadialPoint& left,
                  const RigRadialPoint& right) noexcept {
    switch (metric) {
    case RigRadialMetric::Rotation:
        return AngularDistance(left.rotation, right.rotation);
    case RigRadialMetric::RotationChord: {
        const Quatd& a = left.rotation;
        const Quatd& b = right.rotation;
        const double sign = Dot(a, b) < 0.0 ? -1.0 : 1.0;
        return Quatd(a.x - sign * b.x, a.y - sign * b.y, a.z - sign * b.z, a.w - sign * b.w)
            .Length();
    }
    case RigRadialMetric::Direction:
        return math::Atan2(Cross(left.vector, right.vector).Length(),
                           Dot(left.vector, right.vector));
    case RigRadialMetric::Straight:
        return (left.vector - right.vector).Length();
    case RigRadialMetric::Manhattan: {
        const Vec3d gap = (left.vector - right.vector).GetAbs();
        return gap.x + gap.y + gap.z;
    }
    }

    return 0.0;
}

double FalloffOf(RigRbfKernel kernel, double ratio) noexcept {
    const double square = ratio * ratio;
    switch (kernel) {
    case RigRbfKernel::Gaussian:
        return platform::PlatformMath::Exp(-square);
    case RigRbfKernel::Exponential:
        return platform::PlatformMath::Exp(-2.0 * ratio);
    case RigRbfKernel::Linear:
        return math::Max(1.0 - ratio, 0.0);
    case RigRbfKernel::Cubic:
        return math::Max(1.0 - square * ratio, 0.0);
    case RigRbfKernel::Quintic:
        return math::Max(1.0 - square * square * ratio, 0.0);
    }

    return 0.0;
}

// 정사각 행렬이다. 줄마다 이어 적는다.
struct SquareMatrix {
    double* Row(usize row) const noexcept {
        return values.Data() + row * size;
    }

    void SwapRows(usize first, usize second) const noexcept {
        for (usize column = 0; first != second && column < size; ++column) {
            const double kept = Row(first)[column];
            Row(first)[column] = Row(second)[column];
            Row(second)[column] = kept;
        }
    }

    // to번 줄에 from번 줄의 factor배를 더한다.
    void AddRow(usize to, usize from, double factor) const noexcept {
        for (usize column = 0; column < size; ++column) {
            Row(to)[column] += Row(from)[column] * factor;
        }
    }

    void ScaleRow(usize row, double factor) const noexcept {
        for (usize column = 0; column < size; ++column) {
            Row(row)[column] *= factor;
        }
    }

    // 줄마다 절댓값을 더한 것 가운데 가장 큰 것이다.
    double Norm() const noexcept {
        double most = 0.0;
        for (usize row = 0; row < size; ++row) {
            double sum = 0.0;
            for (usize column = 0; column < size; ++column) {
                sum += math::Abs(Row(row)[column]);
            }

            most = math::Max(most, sum);
        }

        return most;
    }

    Span<double> values;
    usize size;
};

// matrix를 항등으로 만들며 같은 일을 항등에 해서 inverse를 얻는다. 거짓이면 역이 없다.
bool Invert(const SquareMatrix& matrix, const SquareMatrix& inverse) noexcept {
    for (usize row = 0; row < inverse.size; ++row) {
        for (usize column = 0; column < inverse.size; ++column) {
            inverse.Row(row)[column] = row == column ? 1.0 : 0.0;
        }
    }

    for (usize step = 0; step < matrix.size; ++step) {
        usize pivot = step;
        for (usize row = step + 1; row < matrix.size; ++row) {
            if (math::Abs(matrix.Row(row)[step]) > math::Abs(matrix.Row(pivot)[step])) {
                pivot = row;
            }
        }

        const double divisor = matrix.Row(pivot)[step];
        if (math::Abs(divisor) < 1.0 / MaxCondition) {
            return false;
        }

        matrix.SwapRows(step, pivot);
        inverse.SwapRows(step, pivot);
        matrix.ScaleRow(step, 1.0 / divisor);
        inverse.ScaleRow(step, 1.0 / divisor);
        for (usize row = 0; row < matrix.size; ++row) {
            const double factor = matrix.Row(row)[step];
            if (row != step && factor != 0.0) {
                matrix.AddRow(row, step, -factor);
                inverse.AddRow(row, step, -factor);
            }
        }
    }

    return true;
}

} // namespace

double RadialCloseness(const RigRadialShape& shape, const RigRadialPoint& left,
                       const RigRadialPoint& right) noexcept {
    return FalloffOf(shape.kernel, DistanceOf(shape.metric, left, right) / shape.radius);
}

Vec3d TwistDirection(const Quatd& rotation, const Vec3d& axis) noexcept {
    const double sine = Dot(Vec3d(rotation.x, rotation.y, rotation.z), axis);
    const double angle = 2.0 * math::Atan2(sine, rotation.w);
    return Vec3d(math::Cos(angle), math::Sin(angle), 0.0);
}

bool SolveRadialCoefficients(const RigRadialShape& shape, Span<const RigRadialPoint> targets,
                             Span<double> coefficients, Span<double> work) noexcept {
    const usize count = targets.Size();
    ROCKS_ASSERT(coefficients.Size() == count * count && work.Size() == count * count);
    const SquareMatrix matrix{work, count};
    const SquareMatrix inverse{coefficients, count};
    for (usize row = 0; row < count; ++row) {
        for (usize column = 0; column <= row; ++column) {
            const double closeness = RadialCloseness(shape, targets[row], targets[column]);
            matrix.Row(row)[column] = closeness;
            matrix.Row(column)[row] = closeness;
        }
    }

    const double norm = matrix.Norm();
    // 비교를 뒤집지 않는다. NaN이면 풀지 못한 것이다.
    return Invert(matrix, inverse) && norm * inverse.Norm() <= MaxCondition;
}

void ReadRadialWeights(const RigRadialShape& shape, Span<const RigRadialPoint> targets,
                       Span<const double> coefficients, const RigRadialPoint& input,
                       Span<double> closeness, Span<double> weights) noexcept {
    const usize count = targets.Size();
    ROCKS_ASSERT(coefficients.Size() == count * count && closeness.Size() == count &&
                 weights.Size() == count);
    for (usize index = 0; index < count; ++index) {
        closeness[index] = RadialCloseness(shape, input, targets[index]);
    }

    for (usize row = 0; row < count; ++row) {
        double weight = 0.0;
        for (usize column = 0; column < count; ++column) {
            weight += coefficients[row * count + column] * closeness[column];
        }

        weights[row] = math::Clamp(weight, 0.0, 1.0);
    }
}

} // namespace rocks::rig_nodes
