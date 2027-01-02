#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Subgraph/PlantNodeOrigins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphSource.h>

// 식물 그래프의 푼 문서다(Docs/Design/Foliage 21.9절): 문서의 사본에서 밖으로 낸 값이 노드의 설정에
// 들어 있고 Subgraph가 펼쳐져 있다. 계획, Export와 Bark Sheet 노드 찾기, 내보내기가 모두 이것을
// 읽는다. 원래 문서는 바뀌지 않는다.
//
// 사용 예:
//   PlantResolvedDocument resolved(allocator);
//   if (auto built = resolved.Build(nodes, objects, access, graph.document,
//                                   graph.parameters.View(), {}, problems);
//       !built) { ... }
//   // graph를 빌린 것을 놓은 뒤에 부른다.
//   if (auto opened = resolved.OpenSubgraphs(nodes, objects, access, graphId, graphs, problems);
//       !opened) { ... }
//   plan.Build(nodes, objects, access, resolved.Document(), targets, problems);
//   for (PlantGraphProblem& problem : problems) { resolved.Origins().Explain(problem); }
//
// 수명: allocator는 이 값보다 오래 산다. 만든 뒤에는 원래 문서와 값의 목록이 없어도 된다. 만들기는
// objects의 소유 스레드에서 한다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantResolvedDocument {
public:
    explicit PlantResolvedDocument(Allocator& allocator) noexcept;

    PlantResolvedDocument(const PlantResolvedDocument&) = delete;
    PlantResolvedDocument& operator=(const PlantResolvedDocument&) = delete;

    // document의 사본에 parameters의 값을 넣는다. overrides에 같은 id와 형식의 것이 있으면 그 값을
    // 쓴다. 같은 id가 여럿이면 앞의 것이다. 경고는 성공해도 problems에 더한다. 실패하면 문서는
    // 빈다.
    //
    // 오류: 넣을 수 없는 값이 있으면 InvalidArgument이고 problems에 BadParameter나 BadSettings가
    // 있다. 할당 실패.
    Result<void> Build(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                       const ObjectAccessContext& access, const nodegraph::GraphDocument& document,
                       Span<const PlantGraphParameter> parameters,
                       Span<const PlantParameterOverride> overrides,
                       Array<PlantGraphProblem>& problems) noexcept;

    // 만든 문서의 Subgraph를 안쪽 그래프의 노드로 펼치고 Graph Input과 Graph Output을 없앤다
    // (Docs/Design/Foliage 21.10절). self는 만든 그래프의 에셋이다. Build 뒤에 한 번 부른다.
    //
    // 펼칠 수 없는 Subgraph는 그대로 두고 까닭을 Origins에 적는다. 그 노드를 계산하려고 하면 계획이
    // UnknownNode를 내고 Explain이 까닭으로 바꾼다. 안쪽 값의 경고는 problems에 더한다.
    //
    // 오류: 할당 실패, 다른 스레드. 실패하면 문서는 빈다.
    Result<void> OpenSubgraphs(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                               const ObjectAccessContext& access, AssetId self,
                               PlantSubgraphSource& source,
                               Array<PlantGraphProblem>& problems) noexcept;

    // 만든 문서에서 node의 설정 필드 field가 머티리얼 에셋 material을 가리키게 한다. 오류: 그런
    // 노드나 필드가 없으면 NotFound, 할당 실패.
    Result<void> SetMaterial(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                             const ObjectAccessContext& access, const Guid& node, const Guid& field,
                             AssetId material) noexcept;

    // 펼친 문서에서 node의 출력 핀 pin 하나만 볼 노드를 더하고 그 Guid를 준다. 계획의 대상으로 쓰면
    // 그 핀의 값을 계산한다. 접은 노드를 바로 대상으로 쓰면 첫 출력이다.
    //
    // 사용 예(출력이 여럿인 Subgraph에서 고른 것 보기):
    //   auto shown = resolved.AddPeek(nodes, subgraph, key);
    //   const Guid targets[] = {shown ? shown.Value() : subgraph};
    //
    // 오류: 그런 노드가 없으면 NotFound, 할당 실패.
    Result<Guid> AddPeek(const PlantGraphNodeRegistry& nodes, const Guid& node, Name pin) noexcept;

    const nodegraph::GraphDocument& Document() const noexcept {
        return document_;
    }

    // 펼친 노드가 원래 어디의 것인지다.
    const PlantNodeOrigins& Origins() const noexcept {
        return origins_;
    }

private:
    Allocator& allocator_;
    nodegraph::GraphDocument document_;
    PlantNodeOrigins origins_;
};

} // namespace rocks::plant
