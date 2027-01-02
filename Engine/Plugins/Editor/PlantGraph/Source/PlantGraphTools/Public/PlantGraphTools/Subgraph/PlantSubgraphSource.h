#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/PlantGraph.h>

namespace rocks::plant {

// Subgraph 노드가 가리키는 그래프를 주는 곳이다(Docs/Design/Foliage 21.10절). 제품은
// PlantPackageGraphs를 쓰고 시험은 손으로 만든 그래프를 준다.
//
// 스레드: 문서를 푸는 스레드에서만 부른다.
class PlantSubgraphSource {
public:
    // 빌린 그래프를 읽는다. 부르는 동안에만 유효하다. 안에서 다른 에셋을 열지 않는다.
    using Reader = Delegate<Result<void>(const nodegraph::GraphDocument& document,
                                         Span<const PlantGraphParameter> parameters)>;

    virtual ~PlantSubgraphSource() noexcept = default;

    // graph의 지금 내용으로 reader를 한 번 부른다. graph는 null이 아니다. 오류: 없는 에셋 NotFound,
    // 다른 종류의 에셋 TypeMismatch 등 여는 오류, reader의 오류.
    virtual Result<void> Read(const SoftObjectRef<PlantGraph>& graph,
                              const Reader& reader) noexcept = 0;
};

} // namespace rocks::plant
