#pragma once

#include <PolyteBuild/PolyteEncode.h>

#include "PolyteClusterCode.h"
#include "PolytePagePlan.h"

// culling이 내려가는 노드 트리다(Docs/Design/Polyte 3.4절, UE NaniteEncodeHierarchy.cpp).
namespace rocks::polyte_build {

// out.parts마다 잎 칸 하나를 둔 트리를 만들어 out.hierarchyWords·hierarchyDepth와
// parts의 hierarchySlot을 채운다. 단계마다 따로 만든 트리를 한 뿌리 아래에 묶고 넓이 우선으로
// 번호를 매긴다. 오류: 할당 실패, 노드가 65536개를 넘으면 CapacityExceeded.
Result<void> BuildHierarchy(const PolyteDag& dag, Span<const ClusterCode> codes,
                            const PagePlan& plan, PolyteEncodedMesh& out) noexcept;

} // namespace rocks::polyte_build
