#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphFlatten.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>

// 고른 노드를 계산하는 데 필요한 접힌 노드를 펴고, 접힌 노드나 그 경계를 골랐으면 값을 내는
// 안쪽이나 바깥쪽 노드를 찾는다(Docs/Design/Foliage 15.5절). PlantGraphPlan::Build가 만들어 한 번
// 쓴다.
//
// 펴지 않은 접힌 노드의 문제는 알리지 않는다. 고른 노드와 이어지지 않은 것이기 때문이다.
namespace rocks::plant {

class PlantGraphOpener {
public:
    PlantGraphOpener(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                     const nodegraph::GraphDocument& document,
                     const nodegraph::Graph& main) noexcept;

    // 문제가 있으면 InvalidArgument이고 그것을 problems에 더한다. 그 밖의 오류: 문서에 없는 노드면
    // NotFound, 할당 실패.
    Result<void> Run(Span<const Guid> targets, Array<PlantGraphProblem>& problems) noexcept;

    // 계산할 노드가 모두 든 그래프다. 문서나 이 값의 것이다.
    const nodegraph::Graph& Opened() const noexcept {
        return isFlat_ ? flat_ : main_;
    }

    // 접힌 노드에서 꺼낸 노드의 원래 그래프다.
    Span<const nodegraph::FlattenedNodeOwner> Owners() const noexcept {
        return owners_.View();
    }

    // Run의 targets 차례로, 값을 내는 노드다.
    Span<const Guid> Targets() const noexcept {
        return targets_.View();
    }

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // 문서에서 노드가 있는 자리다.
    struct Place {
        uint32 graph = 0;
        uint32 node = 0;
    };

    // 값을 내는 출력이다. pin이 None이면 첫 출력이다.
    struct Source {
        Guid node{};
        Name pin;
    };

    Result<void> Index() noexcept;
    // target이 접힌 노드나 경계 노드면 그 값을 내는 노드다. 문제가 있으면 problem_을 채운다.
    Result<Guid> Resolve(Guid target) noexcept;
    // 접힌 노드의 경계를 한 번 지난다. 경계가 아니면 None을 pin으로 그대로 돌려준다.
    Source Pass(const Source& source, const Place& place) noexcept;
    Source PassReroute(const Source& source, const nodegraph::Graph& graph) const noexcept;
    // 그래프의 node로 들어오는 pin의 간선이 오는 곳이다. 없으면 빠진 입력 문제다.
    Source FollowInput(uint32 graph, Guid node, Name pin) noexcept;
    Source Fail(PlantGraphProblemKind kind, Guid node, uint32 graph) noexcept;
    // id를 담은 주 그래프의 노드다(접힌 노드 안이면 가장 바깥의 접힌 노드). 없으면 None이다.
    uint32 FindOutermost(Guid id) const noexcept;
    // 설정에 따라 닫힌 핀(PlantNodeType::openInputs)으로 들어오는 간선인지다. 오류: 할당 실패.
    Result<bool> IsIntoClosedPin(const nodegraph::GraphEdge& edge,
                                 const nodegraph::GraphNode& node) const noexcept;
    // targets_와 그 앞의 노드만 담은 주 그래프의 사본을 만든다.
    Result<void> KeepNeeded(nodegraph::Graph& kept) noexcept;
    // 펼 수 없는 접힌 노드를 모두 problems에 더한다.
    Result<void> Flatten(Array<PlantGraphProblem>& problems) noexcept;

    Allocator& allocator_;
    const PlantGraphNodeRegistry& nodes_;
    const nodegraph::GraphDocument& document_;
    const nodegraph::Graph& main_;
    Name collapsedType_;
    Name inputType_;
    Name outputType_;
    HashMap<Guid, Place> places_;
    // 접힌 노드에서 그 안의 그래프로 간다.
    HashMap<Guid, uint32> insides_;
    nodegraph::Graph flat_;
    bool isFlat_ = false;
    Array<nodegraph::FlattenedNodeOwner> owners_;
    Array<Guid> targets_;
    PlantGraphProblem problem_;
};

} // namespace rocks::plant
