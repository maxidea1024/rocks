#pragma once

#include "MeshLaplacian.h"

namespace rocks {

class MeshOperationStop;

// (LᵀL + W)d = f를 푼다(UE FConstrainedMeshDeformationSolver). L은 MeshLaplacian, W는 정점마다의
// 무게, d는 경계가 아닌 정점이 옮겨 갈 거리다. 경계는 움직이지 않는다. 자리가 아니라 거리를 풀어서
// 원점에서 먼 메시에서도 정확하다.
//
// 행렬은 대칭이고 무게가 모두 양수면 양의 정부호이므로 LDLᵀ로 나눈다. 채워지는 칸을 줄이려고 정점을
// 자리로 반씩 나눠 번호를 매긴다(nested dissection).
//
// 사용 예:
//   MeshBiharmonicSolver solver(allocator);
//   solver.Prepare(mesh, MeshLaplacianWeights::Uniform);
//   solver.Factor(weights, stop);
//   solver.Bend(positions, forces);          // f에 -LᵀL x를 더한다
//   solver.Solve(forces);                    // f가 d가 된다
class MeshBiharmonicSolver {
public:
    explicit MeshBiharmonicSolver(Allocator& allocator) noexcept;

    // 오류: 할당 실패, 채운 칸의 수가 32비트를 넘으면 CapacityExceeded.
    Result<void> Prepare(const DynamicMesh& mesh, MeshLaplacianWeights weights) noexcept;

    const MeshLaplacian& Laplacian() const noexcept {
        return laplacian_;
    }

    // 줄마다의 무게(양수)로 행렬을 나눈다. stop이 참이 되어 그만뒀으면 거짓이다. 오류: 유한하지
    // 않은 값이 나오면 InvalidArgument.
    Result<bool> Factor(Span<const double> weights, const MeshOperationStop& stop) noexcept;
    // 줄마다의 힘에 -LᵀL x를 더한다. positions는 정점 번호로 찾고 경계의 자리도 센다.
    void Bend(Span<const Vec3d> positions, Span<Vec3d> forces) const noexcept;
    // 줄마다의 힘을 옮겨 갈 거리로 바꾼다.
    void Solve(Span<Vec3d> forces) noexcept;

private:
    void Order(const DynamicMesh& mesh) noexcept;
    Result<void> CountFill() noexcept;
    template <typename Visit>
    void VisitCoupled(uint32 row, const Visit& visit) const noexcept;

    MeshLaplacian laplacian_;
    // 나누는 차례와 그 역이다.
    Array<uint32> order_;
    Array<uint32> placeOf_;
    // Order가 쓰는 표시다.
    Array<uint32> marks_;
    Array<uint32> parents_;
    // L의 열이다(대각의 1은 담지 않는다).
    Array<uint32> starts_;
    Array<uint32> rows_;
    Array<double> lower_;
    Array<double> pivots_;
    // 나누는 동안의 자리다.
    Array<uint32> filled_;
    Array<uint32> path_;
    Array<uint32> flags_;
    Array<double> sums_;
    Array<Vec3d> ordered_;
};

} // namespace rocks
