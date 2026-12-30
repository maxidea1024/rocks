#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MeshReduction/MeshSimplify.h>
#include <PolyteBuild/PolyteClusterSet.h>

#include "PolyteWorkMesh.h"

// 여러 cluster를 한 메시로 모아 줄일 때 쓰는 것이다(Docs/Design/Polyte 2.4·3.5절). 묶음 축소와
// 대체 메시가 함께 쓴다.
namespace rocks::polyte_build {

// 축소기에 넘길 속성 가중치다.
struct ReductionWeights {
    float values[MeshSimplifyMaxAttributes] = {};
};

// 고른 cluster를 한 메시로 모은다. 함께 쓰는 정점은 합치고 섹션과 UV가 거울처럼 뒤집히는 경계는
// 나눈다. locked는 cluster 차례로 이어 붙인 정점마다의 잠금 표시이고, 비어 있으면 잠근 정점이
// 없다. 오류: 할당 실패.
Result<void> MergePolyteClusters(const PolyteClusterSet& set, Span<const uint32> clusters,
                                 Span<const uint8> locked, WorkMesh& work) noexcept;

// 가중치를 고른다. UV의 가중치는 삼각형 하나의 평균 UV 크기에 맞춘다. lerpUvs가 거짓이면 0이다.
ReductionWeights ChooseReductionWeights(const WorkMesh& work, bool lerpUvs) noexcept;

// UV 이음매를 지킨 축소의 오차(cm)가 넘은 축소보다 많이 크지 않은지다(2.2절). 평평한 묶음은 두
// 오차가 모두 0에 가까워 비율이 뜻이 없으므로, 묶음 크기에 견줘 아주 작은 오차는 늘 받는다.
bool AcceptsUvSeams(const WorkMesh& work, float keptError, float crossedError) noexcept;

// 축소가 섞은 속성을 다시 바른 값으로 고친다(UE CorrectAttributes). 잠근 정점은 그대로다.
void CorrectReducedAttributes(const WorkMesh& work, Span<float> attributes) noexcept;

} // namespace rocks::polyte_build
