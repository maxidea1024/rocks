#pragma once

#include <PolyteBuild/PolyteEncode.h>

#include "PolyteClusterCode.h"

// cluster 조각을 page에 나누어 놓는다(Docs/Design/Polyte 3.3절, UE NaniteEncodePageAssignment.cpp).
namespace rocks::polyte_build {

// 조각 하나가 놓인 자리다.
struct PiecePlace {
    uint32 page = 0;
    uint32 index = 0;
};

struct PagePlan {
    explicit PagePlan(Allocator& allocator) noexcept
        : places(allocator), pieces(allocator), pageStarts(allocator) {
    }

    // 조각마다의 자리다.
    Array<PiecePlace> places;
    // page 차례로 늘어놓은 조각 번호와, page마다의 시작이다(하나 더 있다).
    Array<uint32> pieces;
    Array<uint32> pageStarts;
};

// out의 pages·parts·groups·groupParents·pageDependencies·rootPageCount를 채운다. 뿌리 묶음을 먼저
// 루트 page에 모두 놓고, 그다음은 거친 단계부터, 한 단계 안에서는 가까운 묶음끼리 놓는다. 조립
// 메시는 부품의 뿌리, 메시, 부품마다의 나머지 차례다. pieces의 앞 dag.set.clusters.Size()개는
// cluster와 번호가 같고 나머지는 next로 이어진다. 오류: 할당 실패, page가 65536개를 넘으면
// CapacityExceeded.
Result<void> PlanPages(const PolyteDag& dag, Span<const ClusterPiece> pieces,
                       Span<const ClusterCode> codes, uint32 minimumResidencyKb, PagePlan& plan,
                       PolyteEncodedMesh& out) noexcept;

} // namespace rocks::polyte_build
