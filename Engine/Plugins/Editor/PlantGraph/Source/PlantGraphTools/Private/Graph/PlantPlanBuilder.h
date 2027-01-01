#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <NodeGraph/GraphFlatten.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>

// 평평하게 편 그래프 하나에서 계산의 차례를 만든다(Docs/Design/Foliage 15.5절).
// PlantGraphPlan::Build가 만들어 한 번 쓴다.
//
// 문제를 찾아도 멈추지 않고 나머지 노드를 마저 본다. 그래야 사용자가 한 번에 모두 고칠 수 있다.
namespace rocks::plant {

class PlantPlanBuilder {
public:
    struct Settings {
        Allocator& allocator;
        const PlantGraphNodeRegistry& nodes;
        ObjectRegistry& objects;
        const ObjectAccessContext& access;
        const nodegraph::Graph& graph;
        // 접힌 노드에서 꺼낸 노드의 원래 그래프다.
        Span<const nodegraph::FlattenedNodeOwner> owners;
        Array<PlantGraphProblem>& problems;
    };

    explicit PlantPlanBuilder(const Settings& settings) noexcept;

    // 오류: PlantGraphPlan::Build와 같다. 문제가 있었으면 성공해도 계획을 버려야 한다.
    Result<void> Run(Span<const Guid> targets, Array<PlantGraphPlan::Step>& steps,
                     Array<uint32>& targetSteps) noexcept;

private:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    enum class Visit : uint8 {
        New,
        // 입력을 보고 있다. 다시 만나면 순환이다.
        Open,
        Done
    };

    struct NodeState {
        const nodegraph::GraphNode* node = nullptr;
        // 재경유이거나 모르는 종류면 null이다.
        const PlantNodeType* type = nullptr;
        Guid graph{};
        Visit visit = Visit::New;
        bool isReported = false;
        uint32 firstEdge = None;
        // 입력 핀 차례의 앞 노드다. 이은 것이 없으면 None이다.
        uint32 inputs[PlantGraphCatalog::MaxInputs] = {};
        uint32 nextInput = 0;
        uint32 step = None;
    };

    Result<void> Index() noexcept;
    // pin으로 들어오는 첫 간선이다. pin이 None이면 아무 간선이나다.
    const nodegraph::GraphEdge* FindEdge(const NodeState& state, Name pin) const noexcept;
    // edge를 거슬러 재경유가 아닌 노드를 찾는다. 이은 것이 없거나 문제가 있으면 None이다. 문제는
    // consumer의 것으로 알린다.
    Result<uint32> Follow(const nodegraph::GraphEdge* edge, uint32 consumer) noexcept;
    // index를 열고 입력 노드를 찾는다.
    Result<void> Open(uint32 index) noexcept;
    // index와 그 앞의 노드를 모두 steps에 넣는다.
    Result<void> Collect(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept;
    Result<void> Finish(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept;
    // 노드마다 문제 하나만 알린다.
    Result<void> Report(PlantGraphProblemKind kind, uint32 index,
                        ErrorCode error = ErrorCode::None) noexcept;

    Settings settings_;
    Array<NodeState> nodes_;
    HashMap<Guid, uint32> byId_;
    // 간선마다, 같은 노드로 들어오는 다음 간선이다.
    Array<uint32> nextEdge_;
    Array<uint32> stack_;
};

} // namespace rocks::plant
