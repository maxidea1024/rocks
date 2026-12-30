#include "RigRotationMean.h"

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

constexpr uint32 Size = 4;

// 대칭 행렬을 Jacobi 회전으로 대각으로 만든다. matrix의 대각이 고윳값이고, vectors의 열이 그
// 고유벡터다.
void Diagonalize(double (&matrix)[Size][Size], double (&vectors)[Size][Size]) noexcept {
    // 한 바퀴마다 어긋남이 제곱으로 줄어 몇 바퀴면 0이다.
    constexpr uint32 Sweeps = 12;
    for (uint32 sweep = 0; sweep < Sweeps; ++sweep) {
        bool isDone = true;
        for (uint32 first = 0; first + 1 < Size; ++first) {
            for (uint32 second = first + 1; second < Size; ++second) {
                const double shared = matrix[first][second];
                if (shared == 0.0) {
                    continue;
                }

                isDone = false;
                const double angle =
                    0.5 * math::Atan2(2.0 * shared, matrix[first][first] - matrix[second][second]);
                const double cosine = math::Cos(angle);
                const double sine = math::Sin(angle);
                const auto rotate = [cosine, sine](double& left, double& right) noexcept {
                    const double kept = left;
                    left = kept * cosine + right * sine;
                    right = right * cosine - kept * sine;
                };
                for (uint32 index = 0; index < Size; ++index) {
                    rotate(matrix[index][first], matrix[index][second]);
                    rotate(vectors[index][first], vectors[index][second]);
                }

                for (uint32 index = 0; index < Size; ++index) {
                    rotate(matrix[first][index], matrix[second][index]);
                }

                matrix[first][second] = 0.0;
                matrix[second][first] = 0.0;
            }
        }

        if (isDone) {
            return;
        }
    }
}

} // namespace

void RigRotationMean::Add(const Quatd& rotation, double weight) noexcept {
    const double parts[Size] = {rotation.x, rotation.y, rotation.z, rotation.w};
    for (uint32 row = 0; row < Size; ++row) {
        for (uint32 column = row; column < Size; ++column) {
            sums_[row][column] += parts[row] * parts[column] * weight;
        }
    }

    if (weight > most_) {
        most_ = weight;
        heaviest_ = rotation;
    }
}

Quatd RigRotationMean::Result() const noexcept {
    double matrix[Size][Size];
    double vectors[Size][Size];
    for (uint32 row = 0; row < Size; ++row) {
        for (uint32 column = 0; column < Size; ++column) {
            matrix[row][column] = row <= column ? sums_[row][column] : sums_[column][row];
            vectors[row][column] = row == column ? 1.0 : 0.0;
        }
    }

    Diagonalize(matrix, vectors);
    uint32 best = 0;
    for (uint32 index = 1; index < Size; ++index) {
        best = matrix[index][index] > matrix[best][best] ? index : best;
    }

    double next = 0.0;
    for (uint32 index = 0; index < Size; ++index) {
        next = index == best ? next : math::Max(next, matrix[index][index]);
    }

    constexpr double SmallestLead = 1.0e-12;
    const double lead = matrix[best][best] - next;
    if (!(lead > matrix[best][best] * SmallestLead)) {
        return heaviest_;
    }

    const Quatd mean(vectors[0][best], vectors[1][best], vectors[2][best], vectors[3][best]);
    return Dot(mean, heaviest_) < 0.0 ? Quatd(-mean.x, -mean.y, -mean.z, -mean.w) : mean;
}

} // namespace rocks::rig_nodes
