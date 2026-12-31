#include "PolyteSggx.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_sggx {

// 가장 큰 고윳값의 이 배수보다 작은 고윳값은 0으로 본다. 완전한 평면에서 반올림으로 남은 값이 축을
// 정하지 않게 한다.
constexpr double NoiseFloor = 1.0e-9;
// roughness의 상한이다. 부호로 바꾸면 끝 값이다.
constexpr double MaxRoughness = 1.0e4;

constexpr uint32 MaxSweeps = 32;

struct Eigen {
    double values[3] = {};
    // vectors[k]가 values[k]의 고유 벡터다.
    Vec3d vectors[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
};

// 대칭 행렬의 고윳값을 Jacobi 회전으로 구한다. 덧셈·곱셈·나눗셈·제곱근만 써서 기계마다 같다.
Eigen SolveSymmetric(const SggxMatrix& matrix) noexcept {
    double a[3][3] = {{matrix.xx, matrix.xy, matrix.xz},
                      {matrix.xy, matrix.yy, matrix.yz},
                      {matrix.xz, matrix.yz, matrix.zz}};
    Eigen out;
    double v[3][3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    for (uint32 sweep = 0; sweep < MaxSweeps; ++sweep) {
        bool rotated = false;
        for (uint32 p = 0; p < 2; ++p) {
            for (uint32 q = p + 1; q < 3; ++q) {
                const double off = a[p][q];
                // 대각선에 더해도 바뀌지 않으면 끝난 것이다.
                if (a[p][p] + off == a[p][p] && a[q][q] + off == a[q][q]) {
                    continue;
                }

                rotated = true;
                const double theta = (a[q][q] - a[p][p]) / (2.0 * off);
                const double magnitude = math::Abs(theta) + math::Sqrt(theta * theta + 1.0);
                const double t = (theta < 0.0 ? -1.0 : 1.0) / magnitude;
                const double c = 1.0 / math::Sqrt(t * t + 1.0);
                const double s = t * c;
                const uint32 r = 3 - p - q;
                const double app = a[p][p];
                const double aqq = a[q][q];
                const double arp = a[r][p];
                const double arq = a[r][q];
                a[p][p] = app - t * off;
                a[q][q] = aqq + t * off;
                a[p][q] = a[q][p] = 0.0;
                a[r][p] = a[p][r] = c * arp - s * arq;
                a[r][q] = a[q][r] = s * arp + c * arq;
                for (auto& row : v) {
                    const double vp = row[p];
                    const double vq = row[q];
                    row[p] = c * vp - s * vq;
                    row[q] = s * vp + c * vq;
                }
            }
        }

        if (!rotated) {
            break;
        }
    }

    for (uint32 index = 0; index < 3; ++index) {
        out.values[index] = a[index][index];
        out.vectors[index] = Vec3d(v[0][index], v[1][index], v[2][index]);
    }

    return out;
}

// 0 ÷ 0은 1이다.
double Ratio(double larger, double smaller) noexcept {
    return larger == smaller ? 1.0 : smaller > 0.0 ? larger / smaller : MaxRoughness * MaxRoughness;
}

// 회전을 거듭하며 쌓인 길이의 오차를 없앤다. 고유 벡터는 0이 아니다.
Vec3d UnitVector(const Vec3d& vector) noexcept {
    return vector / vector.Length();
}

} // namespace polyte_sggx

} // namespace

double SggxMatrix::ProjectedArea(const Vec3d& direction) const noexcept {
    const double squared = xx * direction.x * direction.x + yy * direction.y * direction.y +
                           zz * direction.z * direction.z +
                           2.0 * (xy * direction.x * direction.y + xz * direction.x * direction.z +
                                  yz * direction.y * direction.z);
    return math::Sqrt(math::Max(squared, 0.0));
}

SggxLobe FitSggxLobe(const SggxMatrix& matrix) noexcept {
    using namespace polyte_sggx;
    SggxLobe lobe;
    const Eigen eigen = SolveSymmetric(matrix);
    // 큰 것부터 늘어놓는다. 같으면 앞의 축이 먼저다.
    uint32 order[3] = {0, 1, 2};
    for (uint32 pass = 0; pass < 2; ++pass) {
        for (uint32 at = 0; at < 2; ++at) {
            if (eigen.values[order[at]] < eigen.values[order[at + 1]]) {
                const uint32 moved = order[at];
                order[at] = order[at + 1];
                order[at + 1] = moved;
            }
        }
    }

    const double largest = eigen.values[order[0]];
    if (!(largest > 0.0)) {
        return lobe;
    }

    double values[3] = {};
    for (uint32 index = 0; index < 3; ++index) {
        const double value = eigen.values[order[index]];
        values[index] = value > largest * NoiseFloor ? value : 0.0;
    }

    // 나머지 둘과 더 다른 바깥 고윳값의 축이다.
    const bool flat = Ratio(values[0], values[1]) >= Ratio(values[1], values[2]);
    lobe.axis = UnitVector(eigen.vectors[order[flat ? 0 : 2]]);
    const double along = flat ? values[0] : values[2];
    const double across = flat ? (values[1] + values[2]) * 0.5 : (values[0] + values[1]) * 0.5;
    lobe.roughness =
        along > 0.0 ? math::Min(math::Sqrt(across / along), MaxRoughness) : MaxRoughness;
    return lobe;
}

uint8 EncodeSggxRoughness(double roughness) noexcept {
    const double value = roughness <= 1.0 ? 0.5 * roughness : 1.0 - 0.5 / roughness;
    return static_cast<uint8>(deterministic::RoundHalfEven(math::Clamp(value, 0.0, 1.0) * 255.0));
}

double DecodeSggxRoughness(uint8 value) noexcept {
    const double stored = static_cast<double>(value) / 255.0;
    return stored <= 0.5 ? 2.0 * stored
                         : 0.5 / math::Max(1.0 - stored, 0.5 / polyte_sggx::MaxRoughness);
}

} // namespace rocks::polyte_build
