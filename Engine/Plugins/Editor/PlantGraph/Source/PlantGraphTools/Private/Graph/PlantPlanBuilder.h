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
        // 없어도 된다.
        PlantMeshSource* meshes = nullptr;
        PlantSurfaceSource* surfaces = nullptr;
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
        // inputs_에서 이 노드의 입력이 있는 구간이다. nextInput은 다음에 볼 것이다.
        uint32 firstInput = 0;
        uint32 inputEnd = 0;
        uint32 nextInput = 0;
        // 설정 노드가 값을 거는 곳들이다(PlantNodeWork::Places).
        uint32 places = 0;
        uint32 step = None;
    };

    // 입력 핀과 그 값을 내는 노드다.
    struct Input {
        uint32 pin = 0;
        uint32 node = 0;
    };

    Result<void> Index() noexcept;
    // index의 pin으로 들어오는 간선을 waitingEdges_에 더한다. pin이 None이면 모든 간선이다.
    Result<void> AddEdges(uint32 index, Name pin) noexcept;
    // consumer의 pin에 이은 노드들을 재경유를 지나 found_에 모은다. 두 길로 온 노드는 한 번만
    // 든다. 문제는 consumer의 것으로 알린다. isOptional이면 들어오는 것이 없는 재경유는 잇지 않은
    // 것과 같다.
    Result<void> Follow(uint32 consumer, Name pin, bool isOptional) noexcept;
    // 간선 하나를 거슬러 간다.
    Result<void> FollowEdge(const nodegraph::GraphEdge& edge, uint32 consumer,
                            bool isOptional) noexcept;
    // 지나온 재경유 index가 재경유만으로 된 고리에 있는지다.
    bool IsRerouteLoop(uint32 index) const noexcept;
    // found_를 consumer의 pin번째 입력으로 둔다.
    Result<void> TakeInputs(uint32 consumer, uint32 pin) noexcept;
    // 같은 핀에 이은 설정 노드들이 같은 곳에 걸렸는지다.
    bool HasSamePlace(const NodeState& state) const noexcept;
    // index를 열고 입력 노드를 찾는다.
    Result<void> Open(uint32 index) noexcept;
    // index와 그 앞의 노드를 모두 steps에 넣는다.
    Result<void> Collect(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept;
    Result<void> Finish(uint32 index, Array<PlantGraphPlan::Step>& steps) noexcept;
    // 노드마다 문제 하나만 알린다.
    Result<void> Report(PlantGraphProblemKind kind, uint32 index, ErrorCode error = ErrorCode::None,
                        uint32 count = 0) noexcept;

    Settings settings_;
    Array<NodeState> nodes_;
    HashMap<Guid, uint32> byId_;
    // 간선마다, 같은 노드로 들어오는 다음 간선이다.
    Array<uint32> nextEdge_;
    Array<Input> inputs_;
    // Follow가 쓰는 것이다: 볼 간선, 이미 지난 재경유, 찾은 노드.
    Array<uint32> waitingEdges_;
    Array<uint32> passed_;
    Array<uint32> found_;
    // 재경유만으로 된 고리를 만났는지다.
    bool isLooped_ = false;
    Array<uint32> stack_;
};

} // namespace rocks::plant
