#include "HlodShearSplit.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks::hlod_build {

namespace {

// 3x3은 몇 번이면 수렴한다. 넉넉한 한도다.
constexpr uint32 MaxSweeps = 32;
// 두 축이 직각이라고 볼 cos이다.
constexpr double RightAngleCosine = 1.0e-15;
// 가장 긴 축에 견줘 이보다 짧은 축은 방향을 믿지 않는다.
constexpr double FlatRatio = 1.0e-12;

// rows의 두 행을 같은 각으로 돌려 직각으로 만들고, 그 회전을 turn에 쌓는다. 이미 직각이면 거짓이다.
bool MakeOrthogonal(Vec3d& first, Vec3d& second, Vec3d& turnFirst, Vec3d& turnSecond) noexcept {
    const double a = Dot(first, first);
    const double b = Dot(second, second);
    const double c = Dot(first, second);
    if (math::Abs(c) <= RightAngleCosine * math::Sqrt(a) * math::Sqrt(b)) {
        return false;
    }

    const double zeta = (b - a) / (2.0 * c);
    const double sign = zeta < 0.0 ? -1.0 : 1.0;
    const double tangent = sign / (math::Abs(zeta) + math::Sqrt(1.0 + zeta * zeta));
    const double cosine = 1.0 / math::Sqrt(1.0 + tangent * tangent);
    const double sine = cosine * tangent;
    const auto rotate = [cosine, sine](Vec3d& x, Vec3d& y) noexcept {
        const Vec3d before = x;
        x = before * cosine - y * sine;
        y = before * sine + y * cosine;
    };
    rotate(first, second);
    rotate(turnFirst, turnSecond);
    return true;
}

// axis와 직각인 단위 벡터 하나다.
Vec3d AnyPerpendicular(const Vec3d& axis) noexcept {
    const Vec3d other = math::Abs(axis.x) < 0.5 ? Vec3d(1.0, 0.0, 0.0) : Vec3d(0.0, 1.0, 0.0);
    const Vec3d made = Cross(axis, other);
    return made / made.Length();
}

Result<Quatd> RotationOf(const Vec3d (&rows)[3]) noexcept {
    return Quatd::TryFromRotationMatrix(Mat4d::FromRows(
        Vec4d(rows[0], 0.0), Vec4d(rows[1], 0.0), Vec4d(rows[2], 0.0), Vec4d(0.0, 0.0, 0.0, 1.0)));
}

} // namespace

// 행 벡터 규약에서 선형 부분은 M = R1 · S · R2다(특잇값 분해). 한쪽 Jacobi로 Q · M의 행을 서로
// 직각으로 만들면 그 길이가 S, 방향이 R2이고 R1은 Q의 전치다.
Result<HlodShearSplit> SplitHlodShear(const Mat4d& matrix) noexcept {
    using Out = Result<HlodShearSplit>;
    if (!matrix.IsFinite() || matrix.At(0, 3) != 0.0 || matrix.At(1, 3) != 0.0 ||
        matrix.At(2, 3) != 0.0 || matrix.At(3, 3) != 1.0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    Vec3d rows[3] = {matrix.GetScaledAxis(0), matrix.GetScaledAxis(1), matrix.GetScaledAxis(2)};
    Vec3d turn[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};
    bool turned = true;
    for (uint32 sweep = 0; turned && sweep < MaxSweeps; ++sweep) {
        turned = MakeOrthogonal(rows[0], rows[1], turn[0], turn[1]);
        turned = MakeOrthogonal(rows[1], rows[2], turn[1], turn[2]) || turned;
        turned = MakeOrthogonal(rows[0], rows[2], turn[0], turn[2]) || turned;
    }

    const double lengths[3] = {rows[0].Length(), rows[1].Length(), rows[2].Length()};
    int longest = 0;
    for (int axis = 1; axis < 3; ++axis) {
        longest = lengths[axis] > lengths[longest] ? axis : longest;
    }

    if (!(lengths[longest] > 0.0) || !math::IsFinite(lengths[longest])) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 납작한 축은 방향이 없으므로 나머지에서 정한다. 가장 짧은 축은 늘 외적으로 구해, 뒤집힌
    // 행렬의 부호가 회전이 아니라 scale에 들어가게 한다.
    const int after = (longest + 1) % 3;
    const int before = (longest + 2) % 3;
    const int middle = lengths[after] >= lengths[before] ? after : before;
    const int shortest = middle == after ? before : after;
    Vec3d axes[3];
    axes[longest] = rows[longest] / lengths[longest];
    axes[middle] = lengths[middle] > FlatRatio * lengths[longest] ? rows[middle] / lengths[middle]
                                                                  : AnyPerpendicular(axes[longest]);
    axes[shortest] = Cross(axes[(shortest + 1) % 3], axes[(shortest + 2) % 3]);

    const Vec3d back[3] = {Vec3d(turn[0].x, turn[1].x, turn[2].x),
                           Vec3d(turn[0].y, turn[1].y, turn[2].y),
                           Vec3d(turn[0].z, turn[1].z, turn[2].z)};
    auto inner = RotationOf(back);
    auto outer = RotationOf(axes);
    if (!inner || !outer) {
        return Out::Failure(!inner ? inner.Error() : outer.Error());
    }

    HlodShearSplit split;
    split.child.rotation = inner.Value();
    split.parent.rotation = outer.Value();
    split.parent.translation = matrix.GetTranslation();
    split.parent.scale = Vec3d(Dot(rows[0], axes[0]), Dot(rows[1], axes[1]), Dot(rows[2], axes[2]));
    return Out::Success(split);
}

} // namespace rocks::hlod_build
