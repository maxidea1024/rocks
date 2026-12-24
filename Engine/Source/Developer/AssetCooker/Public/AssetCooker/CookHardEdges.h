#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Result.h>

// 쿠킹이 보는 Hard 간선이다(Docs/Design/AssetSystem 24.5절).
namespace rocks {

// entry의 Hard 의존과 entry가 선언한 파생 에셋(풀린 것만)을 차례로 visit에 준다. 선언한 파생 에셋은
// 쿠킹 패키지의 의존이 되지만(보통 Hard, 스트리밍 레벨의 셀이 쓰는 것은 Soft) 디스크 패키지의 의존
// 목록에는 없다. 쿠킹 순서와 키의 그래프처럼 Hard 관계 전체가 필요한 곳은 dependencies를 직접 돌지
// 말고 이 함수를 쓴다.
//
// 사용 예:
//   auto walked = ForEachHardCookEdge(index, entry, [&](AssetId dependency) noexcept {
//       return edges.TryPushBack(dependency);
//   });
//
// 오류: visit의 오류(그때 멈춘다).
template <class Visit>
Result<void> ForEachHardCookEdge(const AssetIndex& index, const AssetIndexEntry& entry,
                                 Visit&& visit) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard) {
            continue;
        }

        if (Result<void> visited = visit(dependency.asset); !visited) {
            return visited;
        }
    }

    for (const DerivedAssetEdge& edge : index.DerivedAssetsOf(entry.id)) {
        if (edge.problem != DerivedAssetProblem::None) {
            continue;
        }

        if (Result<void> visited = visit(edge.derived); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
