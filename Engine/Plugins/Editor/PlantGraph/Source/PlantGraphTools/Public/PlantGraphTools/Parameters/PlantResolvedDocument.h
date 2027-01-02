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

// 식물 그래프의 푼 문서다(Docs/Design/Foliage 21.9절): 문서의 사본에서 밖으로 낸 값이 노드의 설정에
// 들어 있다. 계획, Export와 Bark Sheet 노드 찾기, 내보내기가 모두 이것을 읽는다. 원래 문서는 바뀌지
// 않는다.
//
// 사용 예:
//   PlantResolvedDocument resolved(allocator);
//   if (auto built = resolved.Build(nodes, objects, access, graph.document,
//                                   graph.parameters.View(), {}, problems);
//       !built) { ... }
//   plan.Build(nodes, objects, access, resolved.Document(), targets, problems);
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

    // 만든 문서에서 node의 설정 필드 field가 머티리얼 에셋 material을 가리키게 한다. 오류: 그런
    // 노드나 필드가 없으면 NotFound, 할당 실패.
    Result<void> SetMaterial(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                             const ObjectAccessContext& access, const Guid& node, const Guid& field,
                             AssetId material) noexcept;

    const nodegraph::GraphDocument& Document() const noexcept {
        return document_;
    }

private:
    Allocator& allocator_;
    nodegraph::GraphDocument document_;
};

} // namespace rocks::plant
