#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <PlantGraphTools/Graph/PlantNodeWork.h>
#include <PlantGraphTools/Meshes/PlantMeshSource.h>
#include <PlantGraphTools/Surface/PlantSurfaceSource.h>

// 식물 그래프 문서에서 읽어 둔 계산의 차례다(Docs/Design/Foliage 15.5절). 만든 뒤에는 문서와 객체
// Registry를 쓰지 않으므로 다른 스레드에서 PlantGraphRunner로 계산할 수 있다.
//
// 사용 예:
//   PlantGraphPlan plan(allocator);
//   Array<PlantGraphProblem> problems(allocator);
//   const Guid targets[] = {selectedNode};
//   if (auto built = plan.Build(nodes, objects, objects.OwnerAccess(), graph.document, targets,
//                               problems);
//       !built) {
//       // problems의 노드에 까닭을 보인다.
//   }
//
// 스레드: Build는 objects의 소유 스레드에서 부른다. 만든 뒤에는 여러 스레드가 함께 읽을 수 있다.
// 수명: allocator는 이 값과 결과보다 오래 살고 아무 스레드에서나 부를 수 있어야 한다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantGraphPlan {
public:
    // 단계의 입력 하나다.
    struct StepInput {
        // 종류의 입력 핀 차례다.
        uint32 pin = 0;
        // 그 값을 내는 단계다. 늘 이 단계보다 앞이다.
        uint32 step = 0;
    };

    // 노드 하나의 계산이다.
    struct Step {
        explicit Step(Allocator& allocator) noexcept : inputs(allocator) {
        }

        Guid node{};
        // 노드가 든 그래프다(접힌 노드 안이면 그 하위 그래프).
        Guid graph{};
        UniquePtr<PlantNodeWork> work;
        // 핀 차례다. 잇지 않은 선택 입력은 없고, 여럿을 이은 핀은 그 수만큼 있다.
        Array<StepInput> inputs;
        // 결과를 정하는 것(종류, 판, 설정, 입력)의 지문이다.
        ContentHash fingerprint;
    };

    explicit PlantGraphPlan(Allocator& allocator) noexcept;

    // targets의 노드를 계산하는 데 필요한 노드만 담는다. 재경유를 고르면 그 앞의 노드, 접힌 노드나
    // 그 출력 경계를 고르면 첫 출력으로 나가는 안쪽 노드, 입력 경계를 고르면 첫 입력에 이은 바깥
    // 노드다.
    //
    // meshes는 노드가 쓰는 메시를 준다. 없으면 메시를 쓰는 노드는 BadMesh 문제가 된다. 메시를
    // 불러오는 중이면 MeshLoading 문제로 실패하므로, 다 불러온 뒤 다시 만든다.
    // surfaces는 줄기의 단면과 높이 그림을 준다. 없으면 그것을 쓰는 노드는 BadSurface 문제가 된다.
    //
    // 오류: 문서에 문제가 있으면 InvalidArgument와 problems(찾은 것을 모두 더한다), targets에 없는
    // 노드가 있으면 NotFound, 다른 스레드에서 부르면 WrongThread, 할당 실패. 실패하면 빈 계획이다.
    Result<void> Build(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                       const ObjectAccessContext& access, const nodegraph::GraphDocument& document,
                       Span<const Guid> targets, Array<PlantGraphProblem>& problems,
                       PlantMeshSource* meshes = nullptr,
                       PlantSurfaceSource* surfaces = nullptr) noexcept;

    // 앞에서부터 계산한다.
    Span<const Step> Steps() const noexcept {
        return steps_.View();
    }

    // Build의 targets 차례로, 그 값을 내는 단계다.
    Span<const uint32> Targets() const noexcept {
        return targets_.View();
    }

private:
    Allocator& allocator_;
    Array<Step> steps_;
    Array<uint32> targets_;
};

} // namespace rocks::plant
