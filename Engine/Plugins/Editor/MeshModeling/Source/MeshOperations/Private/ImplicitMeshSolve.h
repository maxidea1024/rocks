#pragma once

#include "MeshBiharmonicSolver.h"

namespace rocks {

class DynamicMesh;
class MeshOperationStop;

// 암시적 계산 셋이 함께 쓰는 자리다. 정점 배열은 정점 번호로, 줄 배열은 라플라스 행렬의 줄로
// 찾는다.
class ImplicitMeshSolve {
public:
    explicit ImplicitMeshSolve(DynamicMesh& mesh) noexcept;

    // 정점 수가 달라도 비슷한 모양이 나오게 늘린 세기다(UE가 실험으로 정한 식).
    static double Power(const DynamicMesh& mesh, double smoothness) noexcept;

    Result<void> Prepare(MeshLaplacianWeights weights) noexcept;

    const MeshLaplacian& Laplacian() const noexcept {
        return solver_.Laplacian();
    }

    Span<const Vec3d> Normals() const noexcept {
        return normals_.View();
    }

    // row의 정점이 offset만큼 간 자리를 weight의 제곱으로 붙든다.
    void Pull(uint32 row, const Vec3d& offset, double weight) noexcept {
        pulls_[row] = weight * weight;
        forces_[row] = offset * (weight * weight);
    }

    // 붙든 무게로 행렬을 나눈다. 그만뒀으면 거짓이다.
    Result<bool> Factor(const MeshOperationStop& stop) noexcept {
        return solver_.Factor(pulls_.View(), stop);
    }

    // 한 걸음 옮긴다. flatten이면 지금 자리의 굽음을 펴고, 아니면 지킨다. 힘은 비워진다.
    void Move(bool flatten) noexcept;
    // 옮긴 자리를 메시에 쓴다. 오류: 유한하지 않으면 InvalidArgument(mesh는 그대로다).
    Result<void> Finish() noexcept;

private:
    DynamicMesh& mesh_;
    MeshBiharmonicSolver solver_;
    Array<Vec3d> positions_;
    Array<Vec3d> normals_;
    Array<Vec3d> forces_;
    Array<double> pulls_;
};

} // namespace rocks
