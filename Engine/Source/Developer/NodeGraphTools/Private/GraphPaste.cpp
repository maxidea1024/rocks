#include "GraphFragmentIndex.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraphTools/GraphFragmentPlacement.h>
#include <NodeGraphTools/GraphPaste.h>
#include <Serialization/Record.h>

// 붙여넣기다(Docs/Design/NodeGraph 9.4절 "붙여넣기", 하위 그래프는 10.2절). 노드 판정 → 새 id → 핀
// 판정 → 간선 판정 순으로 붙일 것을 고르고 명령 목록 하나를 만든다: AddGraph와 SetGraphBoundary →
// InsertNode(새 id·위치 이동) → 조각 간선 InsertEdge(원래 순번 순) → 바깥 간선 Connect(같은
// 문서이고 schema가 허락하며 판정이 Make일 때만 — 실행 때도 Make만 받는다) → AddComment와
// SetBookmark. 접힌 노드를 넣을 때 그 그래프와 경계 목록이 이미 있어야 하므로 그래프가 먼저다.
// 판정은 mutator의 명령 규칙을 미리 본다 — 걸리는 것은 진단과 함께 빼서 목록 전체가 거부되지 않게
// 한다.
namespace rocks::nodegraph {
namespace {

bool PasteIdZero(Guid id) noexcept {
    return id.high == 0 && id.low == 0;
}

bool PasteNameNone(Name name) noexcept {
    return name == Name();
}

// 속성 Record schema가 서술의 속성 struct와 맞는가(둘 다 없음 포함 — mutator 규칙과 같다).
bool PropertiesMatch(const NodeTypeDescriptor& descriptor,
                     const PropertyRecord& properties) noexcept {
    if (PasteIdZero(descriptor.propertiesStruct)) {
        return properties.bytes.IsEmpty();
    }

    auto header = ReadRecordHeader(properties.bytes.View());
    return header && header.Value().schema == descriptor.propertiesStruct;
}

// 조각의 노드 하나다.
struct PasteItem {
    explicit PasteItem(Allocator& allocator) noexcept : pins(allocator) {
    }

    const GraphFragmentNode* entry = nullptr;
    // 조각의 그래프 번호다(FragmentRoot는 고른 노드).
    uint32 graph = FragmentRoot;
    const RegisteredNodeType* type = nullptr;
    Guid newId;
    bool kept = true;
    // 붙일 간선이 들어오는지·나가는지다(RequiresBothEnds).
    bool incoming = false;
    bool outgoing = false;
    // 문서당 하나인 종류의 자리를 얻었는지다(CheckSingles).
    bool single = false;
    // 등록된 종류의 핀이다. 핀 판정 뒤에 찬다.
    PinList pins;
};

// 조각의 그래프 하나다. 번호 0(FragmentRoot)은 대상 그래프에 붙는 고른 노드들이다.
struct PasteGraph {
    explicit PasteGraph(Allocator& allocator) noexcept : head(allocator) {
    }

    // FragmentRoot면 nullptr이다.
    const GraphFragmentGraph* source = nullptr;
    // 노드 없이 id·역할·주인·경계만 둔 그래프다(옛 id). 종류 판정의 문맥으로 쓴다.
    Graph head;
    Guid newId;
    // 이 그래프의 노드가 items_에서 차지하는 구간이다.
    usize firstItem = 0;
    usize itemCount = 0;
    // 주인 노드의 items_ 위치다(FragmentRoot는 쓰지 않는다).
    usize owner = 0;
    // CanPlaceNode에 넘길 그래프다. 알 수 없으면 nullptr이다.
    const Graph* context = nullptr;
    bool kept = true;
};

// 조각 간선 하나다.
struct PasteEdge {
    const GraphEdge* source = nullptr;
    uint32 graph = FragmentRoot;
    // 조각 안 위치다(같은 순번의 안정 정렬용).
    usize index = 0;
    // 두 끝 노드의 items_ 위치다. 그 그래프에 없는 끝은 IndexNone이다.
    usize from = IndexNone;
    usize to = IndexNone;
    // 두 끝 핀이 맞는다.
    bool fits = false;
};

// 판정이 끝난 뒤에 내는 간선 진단 하나다.
struct PasteNote {
    GraphPasteCode code = GraphPasteCode::EdgeDropped;
    Guid node;
};

// 토큰 순서다. 같은 핀의 간선을 모으는 데만 쓴다(실행마다 다를 수 있어 결과의 순서로 쓰지 않는다).
int32 ComparePasteNames(Name left, Name right) noexcept {
    if (left == right) {
        return 0;
    }

    if (left.kind != right.kind) {
        return left.kind < right.kind ? -1 : 1;
    }

    if (left.id != right.id) {
        return left.id < right.id ? -1 : 1;
    }

    return left.number < right.number ? -1 : 1;
}

// 노드의 Record 하나가 mutator의 크기 상한을 넘는가.
bool HasLargeRecord(const GraphNode& node) noexcept {
    if (node.properties.bytes.Size() > MaxPropertyRecordBytes) {
        return true;
    }

    for (const PinValueEntry& entry : node.inputDefaults) {
        if (entry.value.bytes.Size() > MaxPropertyRecordBytes) {
            return true;
        }
    }

    for (const RetainedPin& pin : node.retainedPins) {
        if (pin.value.bytes.Size() > MaxPropertyRecordBytes) {
            return true;
        }
    }

    return false;
}

// 붙여넣기 문맥이다(대상 문서는 읽기만 한다).
class PasteBuilder {
public:
    PasteBuilder(const GraphFragment& fragment, const GraphDocument& document,
                 const NodeTypeRegistry& registry, const GraphPasteOptions& options,
                 GraphIdSource& ids, GraphPasteResult& out) noexcept
        : fragment_(fragment), document_(document), registry_(registry), options_(options),
          ids_(ids), out_(out), allocator_(out.nodes.GetAllocator()), view_(document, registry),
          schema_(registry.FindSchema(document.domain)), index_(allocator_), items_(allocator_),
          graphs_(allocator_), byOwner_(allocator_), mapping_(allocator_), scratch_(allocator_),
          edges_(allocator_), internal_(allocator_), external_(allocator_), notes_(allocator_) {
    }

    Result<void> Run() noexcept {
        if (!(fragment_.domain == document_.domain)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        target_ = view_.FindGraph(options_.graph);
        if (target_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto built = index_.Build(fragment_); !built) {
            return built;
        }

        if (index_.Fault() != FragmentFault::None) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        using Step = Result<void> (PasteBuilder::*)() noexcept;
        static constexpr Step Steps[] = {
            &PasteBuilder::CollectItems, &PasteBuilder::CheckItems, &PasteBuilder::CheckSingles,
            &PasteBuilder::AssignIds,    &PasteBuilder::CheckPins,  &PasteBuilder::CollectEdges,
            &PasteBuilder::ChooseEdges,  &PasteBuilder::MapIds,     &PasteBuilder::EmitGraphs,
            &PasteBuilder::EmitNodes,    &PasteBuilder::EmitEdges,  &PasteBuilder::EmitComments};
        for (const Step step : Steps) {
            if (auto done = (this->*step)(); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

private:
    Result<void> Warn(GraphPasteCode code, Guid node, StringView message) noexcept {
        return out_.diagnostics.Add(GraphDiagnosticSeverity::Warning, static_cast<uint32>(code),
                                    options_.targetAsset, options_.graph, node, Name(), message);
    }

    const GraphNode& NodeOf(const PasteItem& item) const noexcept {
        return item.entry->node;
    }

    // graph에서 옛 id가 old인 노드의 items_ 위치다. 그 그래프에 없으면 IndexNone이다.
    usize ItemIn(uint32 graph, Guid old) const noexcept {
        const FragmentNodeSpot* spot = index_.Find(old);
        return spot != nullptr && spot->graph == graph ? graphs_[graph].firstItem + spot->node
                                                       : IndexNone;
    }

    static bool RoleBefore(const Graph& left, const Graph& right) noexcept {
        return left.role != right.role ? left.role < right.role
                                       : left.domainRole < right.domainRole;
    }

    Result<void> AddItems(Span<const GraphFragmentNode> nodes, uint32 graph) noexcept {
        PasteGraph& entry = graphs_[graph];
        entry.firstItem = items_.Size();
        entry.itemCount = nodes.Size();
        for (const GraphFragmentNode& node : nodes) {
            auto item = items_.TryEmplaceBack(allocator_);
            if (!item) {
                return Result<void>::Failure(item.Error());
            }

            item.Value()->entry = &node;
            item.Value()->graph = graph;
            item.Value()->type = registry_.FindNodeType(document_.domain, node.node.type);
        }

        return Result<void>::Success();
    }

    Result<void> CollectItems() noexcept {
        const usize count = fragment_.graphs.Size() + 1;
        // head의 주소를 문맥으로 쓰므로 목록을 다시 옮기지 않는다.
        if (auto reserved = graphs_.TryReserve(count); !reserved) {
            return reserved;
        }

        usize total = fragment_.nodes.Size();
        for (const GraphFragmentGraph& graph : fragment_.graphs) {
            total += graph.nodes.Size();
        }

        if (auto reserved = items_.TryReserve(total); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < count; ++index) {
            if (auto added = graphs_.TryEmplaceBack(allocator_); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (auto added = AddItems(fragment_.nodes.View(), FragmentRoot); !added) {
            return added;
        }

        for (usize index = 1; index < count; ++index) {
            const GraphFragmentGraph& source = fragment_.graphs[index - 1];
            PasteGraph& graph = graphs_[index];
            graph.source = &source;
            graph.head.id = source.id;
            graph.head.role = source.role;
            graph.head.domainRole = source.domainRole;
            graph.head.ownerNode = source.ownerNode;
            if (auto copied = graph.head.inputs.TryAppend(source.inputs.View()); !copied) {
                return copied;
            }

            if (auto copied = graph.head.outputs.TryAppend(source.outputs.View()); !copied) {
                return copied;
            }

            if (auto added = AddItems(source.nodes.View(), static_cast<uint32>(index)); !added) {
                return added;
            }
        }

        graphs_[FragmentRoot].newId = options_.graph;
        graphs_[FragmentRoot].context = FindContextGraph(document_, *target_);
        for (const uint32 index : index_.ParentsFirst()) {
            PasteGraph& graph = graphs_[index];
            const FragmentNodeSpot& owner = index_.OwnerOf(index);
            graph.owner = graphs_[owner.graph].firstItem + owner.node;
            graph.context = graph.head.role == GraphRole::Collapsed ? graphs_[owner.graph].context
                                                                    : &graph.head;
            if (auto added = byOwner_.TryPushBack(index); !added) {
                return added;
            }
        }

        algo::Sort(byOwner_.View(), [this](uint32 left, uint32 right) noexcept {
            const PasteGraph& a = graphs_[left];
            const PasteGraph& b = graphs_[right];
            return a.owner != b.owner ? a.owner < b.owner : RoleBefore(a.head, b.head);
        });
        return Result<void>::Success();
    }

    // 빠진 노드가 가진 그래프와 그 안의 노드를 모두 뺀다.
    void DropOrphans() noexcept {
        for (const uint32 index : index_.ParentsFirst()) {
            PasteGraph& graph = graphs_[index];
            graph.kept = graph.kept && items_[graph.owner].kept;
            if (!graph.kept) {
                for (usize at = 0; at < graph.itemCount; ++at) {
                    items_[graph.firstItem + at].kept = false;
                }
            }
        }
    }

    // 남은 노드마다 check를 부르고 거짓이면 뺀다(check가 진단을 낸다). 주인이 앞에 오는 순서로
    // 보므로 빠진 노드의 하위 그래프는 보지 않는다. 접힌 그래프는 경계 노드를 먼저 본다: 경계
    // 노드가 빠지면 그래프 전체와 주인이 빠지고 진단은 그 경계 노드의 것 하나다.
    template <class Check>
    Result<void> FilterItems(Check&& check) noexcept {
        const Span<const uint32> order = index_.ParentsFirst();
        for (usize step = 0; step <= order.Size(); ++step) {
            const uint32 number = step == 0 ? FragmentRoot : order[step - 1];
            PasteGraph& graph = graphs_[number];
            if (number != FragmentRoot && !items_[graph.owner].kept) {
                graph.kept = false;
                continue;
            }

            for (const bool boundary : {true, false}) {
                for (usize at = 0; graph.kept && at < graph.itemCount; ++at) {
                    PasteItem& item = items_[graph.firstItem + at];
                    const bool isBoundary = registry_.IsBoundary(NodeOf(item).type);
                    if (!item.kept || isBoundary != boundary) {
                        continue;
                    }

                    auto accepted = check(item);
                    if (!accepted) {
                        return Result<void>::Failure(accepted.Error());
                    }

                    if (accepted.Value()) {
                        continue;
                    }

                    item.kept = false;
                    if (isBoundary && graph.head.role == GraphRole::Collapsed &&
                        number != FragmentRoot) {
                        graph.kept = false;
                        items_[graph.owner].kept = false;
                    }
                }
            }
        }

        DropOrphans();
        return Result<void>::Success();
    }

    // 핀과 무관한 노드 판정이다(9.4절 InsertNode 규칙, 10.2절 하위 그래프 확인).
    Result<void> CheckItems() noexcept {
        return FilterItems([this](const PasteItem& item) noexcept { return Accept(item); });
    }

    Result<bool> Accept(const PasteItem& item) noexcept {
        GraphPasteCode code = GraphPasteCode::NodeData;
        StringView message;
        auto data = Judge(item, code, message);
        if (!data) {
            return Result<bool>::Failure(data.Error());
        }

        if (!data.Value()) {
            if (auto warned = Warn(code, NodeOf(item).id, message); !warned) {
                return Result<bool>::Failure(warned.Error());
            }
        }

        return data;
    }

    Result<bool> Judge(const PasteItem& item, GraphPasteCode& code, StringView& message) noexcept {
        const auto reject = [&code, &message](GraphPasteCode why, StringView text) noexcept {
            code = why;
            message = text;
            return Result<bool>::Success(false);
        };

        const GraphNode& node = NodeOf(item);
        if (!item.entry->unresolvedType.IsEmpty()) {
            return reject(GraphPasteCode::UnresolvedProperties,
                          "node properties use an unregistered type");
        }

        auto data = CheckNodeData(node, item.type, message);
        if (!data || !data.Value()) {
            return data;
        }

        if (item.type != nullptr) {
            const NodeTypeDescriptor& descriptor = item.type->descriptor;
            const bool chosen = item.graph == FragmentRoot;
            if (node.typeSchemaVersion != descriptor.schemaVersion) {
                return reject(GraphPasteCode::TypeVersion,
                              "node type version differs from the registered type");
            }

            if (!PropertiesMatch(descriptor, node.properties)) {
                return reject(GraphPasteCode::PropertiesSchema,
                              "node properties do not match the registered type");
            }

            // 하위 그래프 안의 노드는 주인을 복제한 결과이므로 복제·붙여넣기 허락을 묻지 않는다.
            if (chosen && !HasCapability(descriptor.capabilities, NodeCapabilities::CanDuplicate)) {
                return reject(GraphPasteCode::CannotDuplicate, "node type cannot be duplicated");
            }

            const bool boundary = registry_.IsBoundary(node.type);
            if (boundary && graphs_[item.graph].head.role != GraphRole::Collapsed) {
                return reject(GraphPasteCode::NodeData,
                              "boundary nodes belong to collapsed graphs");
            }

            if (node.enableState == NodeEnableState::Disabled &&
                !HasCapability(descriptor.capabilities, NodeCapabilities::AllowDisable)) {
                return reject(GraphPasteCode::NodeData, "node type cannot be disabled");
            }

            if (schema_ != nullptr && chosen &&
                schema_->CanPasteNode(view_, node) == PasteDecision::Deny) {
                return reject(GraphPasteCode::PasteDenied, "domain schema denied pasting the node");
            }

            const Graph* context = graphs_[item.graph].context;
            if (schema_ != nullptr && context != nullptr && !boundary &&
                !schema_->CanPlaceNode(*context, descriptor)) {
                return reject(GraphPasteCode::NodeNotAllowed,
                              "node type is not allowed in the target graph");
            }
        }

        if (!CheckOwnedGraphs(item)) {
            return reject(GraphPasteCode::SubgraphInvalid,
                          "graphs owned by the node are not valid");
        }

        return Result<bool>::Success(true);
    }

    // item이 가진 하위 그래프의 모양이 맞는가(10.2절 "조각 확인").
    bool CheckOwnedGraphs(const PasteItem& item) const noexcept {
        const GraphNode& node = NodeOf(item);
        const usize position = static_cast<usize>(&item - items_.Data());
        const usize first =
            algo::LowerBound(byOwner_.View(), position, [this](uint32 graph, usize value) noexcept {
                return graphs_[graph].owner < value;
            });
        usize collapsed = 0;
        for (usize at = first; at < byOwner_.Size() && graphs_[byOwner_[at]].owner == position;
             ++at) {
            const PasteGraph& graph = graphs_[byOwner_[at]];
            // 같은 역할은 이웃한다.
            const bool repeated =
                at > first && !RoleBefore(graphs_[byOwner_[at - 1]].head, graph.head);
            if (repeated || !CanOwnGraph(registry_, document_.domain, node, graph.head) ||
                !HasValidInterface(graph)) {
                return false;
            }

            collapsed += graph.head.role == GraphRole::Collapsed ? 1 : 0;
        }

        return collapsed == (registry_.IsCollapsed(node.type) ? 1u : 0u);
    }

    // 접힌 그래프는 경계 노드가 하나씩이고 경계 목록이 맞다. 도메인 그래프는 경계 목록이
    // 없다(GI15).
    bool HasValidInterface(const PasteGraph& graph) const noexcept {
        const Graph& head = graph.head;
        const usize pins = head.inputs.Size() + head.outputs.Size();
        if (head.role != GraphRole::Collapsed) {
            return pins == 0;
        }

        if (head.domainRole != 0 || pins > MaxPinsPerNode) {
            return false;
        }

        for (usize position = 0; position < pins; ++position) {
            if (!IsValidBoundaryPin(head.inputs.View(), head.outputs.View(), position)) {
                return false;
            }
        }

        usize inputs = 0;
        usize outputs = 0;
        for (const GraphFragmentNode& entry : graph.source->nodes) {
            inputs += registry_.IsGraphInput(entry.node.type) ? 1 : 0;
            outputs += registry_.IsGraphOutput(entry.node.type) ? 1 : 0;
        }

        return inputs == 1 && outputs == 1;
    }

    // 문서당 하나인 종류가 문서나 앞서 붙이기로 한 노드에 있으면 뺀다. 다른 까닭으로 빠질 노드를
    // 세지 않게 나머지 판정 뒤에 본다.
    Result<void> CheckSingles() noexcept {
        return FilterItems([this](PasteItem& item) noexcept -> Result<bool> {
            if (item.type == nullptr || !HasCapability(item.type->descriptor.capabilities,
                                                       NodeCapabilities::SinglePerDocument)) {
                return Result<bool>::Success(true);
            }

            if (!HasSingle(NodeOf(item).type)) {
                item.single = true;
                return Result<bool>::Success(true);
            }

            auto warned = Warn(GraphPasteCode::SinglePerDocument, NodeOf(item).id,
                               "node type allows one node per document");
            return warned ? Result<bool>::Success(false) : Result<bool>::Failure(warned.Error());
        });
    }

    // 문서나 이미 자리를 얻은 노드에 그 종류가 있는가. 아직 판정하지 않은 노드는 세지 않는다. 뒤에
    // 빠질 수 있기 때문이다.
    bool HasSingle(Name type) const noexcept {
        for (const Graph& graph : document_.graphs) {
            for (const GraphNode& existing : graph.nodes) {
                if (existing.type == type) {
                    return true;
                }
            }
        }

        for (const PasteItem& other : items_) {
            if (other.kept && other.single && NodeOf(other).type == type) {
                return true;
            }
        }

        return false;
    }

    // 종류와 무관한 노드 데이터 규칙이다: 키가 None이 아님·겹치지 않음, 고아 핀 방향, 재경유의 고아
    // 핀, 활성 상태 값.
    Result<bool> CheckNodeData(const GraphNode& node, const RegisteredNodeType* type,
                               StringView& message) noexcept {
        if (node.enableState != NodeEnableState::Enabled &&
            node.enableState != NodeEnableState::Disabled) {
            message = "node enable state is not defined";
            return Result<bool>::Success(false);
        }

        if (HasLargeRecord(node)) {
            message = "node properties or pin values are too large";
            return Result<bool>::Success(false);
        }

        for (usize index = 0; index < node.inputDefaults.Size(); ++index) {
            const Name pin = node.inputDefaults[index].pin;
            for (usize other = 0; other < index; ++other) {
                if (node.inputDefaults[other].pin == pin) {
                    message = "node input default pins repeat";
                    return Result<bool>::Success(false);
                }
            }

            if (PasteNameNone(pin)) {
                message = "node input default pin is None";
                return Result<bool>::Success(false);
            }
        }

        for (usize index = 0; index < node.retainedPins.Size(); ++index) {
            const RetainedPin& pin = node.retainedPins[index];
            for (usize other = 0; other < index; ++other) {
                if (node.retainedPins[other].key == pin.key) {
                    message = "node retained pin keys repeat";
                    return Result<bool>::Success(false);
                }
            }

            if (PasteNameNone(pin.key) ||
                (pin.direction != PinDirection::Input && pin.direction != PinDirection::Output)) {
                message = "node retained pin is not valid";
                return Result<bool>::Success(false);
            }
        }

        if (type != nullptr && node.type == registry_.RerouteType() &&
            !node.retainedPins.IsEmpty()) {
            message = "reroute nodes cannot have retained pins";
            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    // 고른 노드 → 하위 그래프와 그 노드 순으로 새 id를 받는다. 핀 판정에서 빠지는 노드의 id는 쓰지
    // 않고 버린다.
    Result<void> AssignIds() noexcept {
        for (usize index = 0; index < graphs_.Size(); ++index) {
            PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            if (index != FragmentRoot) {
                auto id = ids_.Next();
                if (!id) {
                    return Result<void>::Failure(id.Error());
                }

                graph.newId = id.Value();
            }

            for (usize at = 0; at < graph.itemCount; ++at) {
                PasteItem& item = items_[graph.firstItem + at];
                if (!item.kept) {
                    continue;
                }

                auto id = ids_.Next();
                if (!id) {
                    return Result<void>::Failure(id.Error());
                }

                item.newId = id.Value();
            }
        }

        return CollectMapping();
    }

    // 남은 노드의 옛 id → 새 id 표를 옛 id 순으로 만든다(RemapNodeReferences).
    Result<void> CollectMapping() noexcept {
        mapping_.Clear();
        for (const PasteItem& item : items_) {
            if (!item.kept) {
                continue;
            }

            if (auto added = mapping_.TryPushBack(GraphIdMapping{NodeOf(item).id, item.newId});
                !added) {
                return added;
            }
        }

        algo::Sort(mapping_.View(),
                   [](const GraphIdMapping& left, const GraphIdMapping& right) noexcept {
                       return CompareGuid(left.from, right.from) < 0;
                   });
        return Result<void>::Success();
    }

    // 붙일 노드 값이다: 새 id, 속성 안의 노드 참조를 새 id로 바꾼 속성.
    Result<void> MakeNode(const PasteItem& item, GraphNode& out) noexcept {
        const GraphNode& source = NodeOf(item);
        if (auto cloned = CloneGraphNode(source, out); !cloned) {
            return cloned;
        }

        out.id = item.newId;
        if (schema_ == nullptr || item.type == nullptr || source.properties.bytes.IsEmpty()) {
            return Result<void>::Success();
        }

        return schema_->RemapNodeReferences(view_, source, mapping_.View(), out.properties);
    }

    // 대상 문서에 붙일 그래프와 노드를 더한 임시 문서다. 접힌 노드의 핀은 그 그래프에서 오므로 대상
    // 문서로는 셀 수 없다. 간선은 넣지 않는다(대상 문서에 아직 없는 노드의 핀을 셀 때와 같다).
    Result<void> BuildScratch() noexcept {
        if (auto cloned = CloneGraphDocument(document_, scratch_); !cloned) {
            return cloned;
        }

        for (usize index = 0; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            Graph* destination = nullptr;
            if (index == FragmentRoot) {
                destination = FindScratchGraph(options_.graph);
            } else {
                auto added = scratch_.graphs.TryEmplaceBack(allocator_);
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }

                destination = added.Value();
                if (auto cloned = CloneGraph(graph.head, *destination); !cloned) {
                    return cloned;
                }

                destination->id = graph.newId;
                destination->ownerNode = items_[graph.owner].newId;
            }

            for (usize at = 0; at < graph.itemCount; ++at) {
                const PasteItem& item = items_[graph.firstItem + at];
                if (!item.kept) {
                    continue;
                }

                auto node = destination->nodes.TryEmplaceBack(allocator_);
                if (!node) {
                    return Result<void>::Failure(node.Error());
                }

                if (auto made = MakeNode(item, *node.Value()); !made) {
                    return made;
                }
            }

            algo::Sort(destination->nodes.View(),
                       [](const GraphNode& left, const GraphNode& right) noexcept {
                           return CompareGuid(left.id, right.id) < 0;
                       });
        }

        algo::Sort(scratch_.graphs.View(), [](const Graph& left, const Graph& right) noexcept {
            return CompareGuid(left.id, right.id) < 0;
        });
        return Result<void>::Success();
    }

    Graph* FindScratchGraph(Guid id) noexcept {
        for (Graph& graph : scratch_.graphs) {
            if (graph.id == id) {
                return &graph;
            }
        }

        return nullptr;
    }

    // 알려진 종류의 핀 판정이다: 붙일 그래프에서 핀을 계산할 수 있음, 입력 기본값은 Hidden이 아닌
    // 현재 입력 핀이고 값이 있음(GI14), 고아 핀이 현재 핀을 가리지 않음(GI8). 핀은 간선 판정도
    // 쓴다.
    Result<void> CheckPins() noexcept {
        // 하위 그래프가 없으면 대상 문서로 센 핀과 같다.
        const bool plain = fragment_.graphs.IsEmpty();
        if (!plain) {
            if (auto built = BuildScratch(); !built) {
                return built;
            }
        }

        return FilterItems([this, plain](PasteItem& item) noexcept -> Result<bool> {
            if (item.type == nullptr) {
                return Result<bool>::Success(true);
            }

            StringView message;
            Result<bool> fits =
                plain ? CollectItemPins(document_, *target_, NodeOf(item), item, message)
                      : CollectScratchPins(item, message);
            if (!fits || fits.Value()) {
                return fits;
            }

            if (auto warned = Warn(GraphPasteCode::NodeData, NodeOf(item).id, message); !warned) {
                return Result<bool>::Failure(warned.Error());
            }

            return fits;
        });
    }

    Result<bool> CollectScratchPins(PasteItem& item, StringView& message) noexcept {
        const GraphReadView scratch(scratch_, registry_);
        const Graph* graph = scratch.FindGraph(graphs_[item.graph].newId);
        const GraphNode* node = graph != nullptr ? scratch.FindNode(*graph, item.newId) : nullptr;
        if (node == nullptr) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        return CollectItemPins(scratch_, *graph, *node, item, message);
    }

    Result<bool> CollectItemPins(const GraphDocument& document, const Graph& graph,
                                 const GraphNode& node, PasteItem& item,
                                 StringView& message) noexcept {
        if (auto collected = registry_.CollectPins(document, graph, node, item.pins); !collected) {
            if (collected.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(collected.Error());
            }

            message = "node pins cannot be computed in the target graph";
            return Result<bool>::Success(false);
        }

        for (const PinValueEntry& entry : node.inputDefaults) {
            const PinDescriptor* pin = item.pins.Find(entry.pin);
            if (pin == nullptr || pin->direction != PinDirection::Input ||
                pin->valuePolicy == PinValuePolicy::Hidden || entry.value.bytes.IsEmpty()) {
                message = "node input default does not fit a current input pin";
                return Result<bool>::Success(false);
            }
        }

        for (const RetainedPin& retained : node.retainedPins) {
            if (item.pins.Find(retained.key) != nullptr) {
                message = "node retained pin shadows a current pin";
                return Result<bool>::Success(false);
            }
        }

        return Result<bool>::Success(true);
    }

    // 조각 노드 끝 하나가 InsertEdge 규칙(현재 핀이나 그 노드의 고아 핀, 방향 일치 — 알 수 없는
    // 종류는 None이 아닌 핀)을 지키는가.
    bool EdgeEndFits(const PasteItem& item, Name key, PinDirection direction) const noexcept {
        if (PasteNameNone(key)) {
            return false;
        }

        if (item.type == nullptr) {
            return true;
        }

        if (const PinDescriptor* pin = item.pins.Find(key); pin != nullptr) {
            return pin->direction == direction;
        }

        for (const RetainedPin& retained : NodeOf(item).retainedPins) {
            if (retained.key == key) {
                return retained.direction == direction;
            }
        }

        return false;
    }

    Result<void> AddEdges(Span<const GraphEdge> edges, uint32 graph) noexcept {
        for (usize index = 0; index < edges.Size(); ++index) {
            PasteEdge edge;
            edge.source = &edges[index];
            edge.graph = graph;
            edge.index = index;
            edge.from = ItemIn(graph, edges[index].fromNode);
            edge.to = ItemIn(graph, edges[index].toNode);
            edge.fits =
                edge.from != IndexNone && edge.to != IndexNone && items_[edge.from].kept &&
                items_[edge.to].kept &&
                EdgeEndFits(items_[edge.from], edges[index].fromPin, PinDirection::Output) &&
                EdgeEndFits(items_[edge.to], edges[index].toPin, PinDirection::Input);
            if (auto added = edges_.TryPushBack(edge); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> CollectEdges() noexcept {
        if (auto added = AddEdges(fragment_.edges.View(), FragmentRoot); !added) {
            return added;
        }

        for (usize index = 1; index < graphs_.Size(); ++index) {
            if (!graphs_[index].kept) {
                continue;
            }

            if (auto added =
                    AddEdges(graphs_[index].source->edges.View(), static_cast<uint32>(index));
                !added) {
                return added;
            }
        }

        // 원래 순번 순으로 넣어야 ordered 출력 핀의 끝에 붙이기가 같은 순서를 만든다(같은 순번은
        // 조각 순서 — 안정).
        algo::Sort(edges_.View(), [](const PasteEdge& left, const PasteEdge& right) noexcept {
            if (left.graph != right.graph) {
                return left.graph < right.graph;
            }

            return left.source->order != right.source->order
                       ? left.source->order < right.source->order
                       : left.index < right.index;
        });
        if (auto dropped = DropRepeatedEdges(); !dropped) {
            return dropped;
        }

        if (auto dropped = DropEdgesOverLimit(); !dropped) {
            return dropped;
        }

        return DropRerouteCycles();
    }

    // 끝이 맞는 간선의 번호를 받는 핀끼리 모이게 늘어놓는다. sameSource면 나가는 핀까지 견준다.
    // 견줄 것이 같으면 붙이는 순서다.
    Result<void> GroupEdges(bool sameSource, Array<usize>& out) noexcept {
        out.Clear();
        for (usize index = 0; index < edges_.Size(); ++index) {
            if (!edges_[index].fits) {
                continue;
            }

            if (auto added = out.TryPushBack(index); !added) {
                return added;
            }
        }

        algo::Sort(out.View(), [this, sameSource](usize left, usize right) noexcept {
            const int32 order = CompareEnds(edges_[left], edges_[right], sameSource);
            return order != 0 ? order < 0 : left < right;
        });
        return Result<void>::Success();
    }

    static int32 CompareEnds(const PasteEdge& left, const PasteEdge& right,
                             bool sameSource) noexcept {
        if (left.to != right.to) {
            return left.to < right.to ? -1 : 1;
        }

        const int32 toPin = ComparePasteNames(left.source->toPin, right.source->toPin);
        if (toPin != 0 || !sameSource) {
            return toPin;
        }

        if (left.from != right.from) {
            return left.from < right.from ? -1 : 1;
        }

        return ComparePasteNames(left.source->fromPin, right.source->fromPin);
    }

    // 같은 간선이 여럿이면 처음 것만 남긴다(GI4).
    Result<void> DropRepeatedEdges() noexcept {
        Array<usize> order(allocator_);
        if (auto grouped = GroupEdges(true, order); !grouped) {
            return grouped;
        }

        for (usize at = 1; at < order.Size(); ++at) {
            PasteEdge& edge = edges_[order[at]];
            edge.fits = CompareEnds(edges_[order[at - 1]], edge, true) != 0;
        }

        return Result<void>::Success();
    }

    // 입력 핀의 상한을 넘는 간선은 뒤의 것부터 빠진다(GI3). 고아 핀과 알 수 없는 종류의 핀에는
    // 상한이 없다.
    Result<void> DropEdgesOverLimit() noexcept {
        Array<usize> order(allocator_);
        if (auto grouped = GroupEdges(false, order); !grouped) {
            return grouped;
        }

        usize count = 0;
        for (usize at = 0; at < order.Size(); ++at) {
            PasteEdge& edge = edges_[order[at]];
            const bool samePin = at > 0 && CompareEnds(edges_[order[at - 1]], edge, false) == 0;
            count = samePin ? count + 1 : 1;
            const PasteItem& item = items_[edge.to];
            const PinDescriptor* pin =
                item.type != nullptr ? item.pins.Find(edge.source->toPin) : nullptr;
            edge.fits = pin == nullptr || pin->maxEdges == UnlimitedEdges || count <= pin->maxEdges;
        }

        return Result<void>::Success();
    }

    // 재경유끼리 도는 고리를 닫는 간선을 뺀다(GI10). 재경유의 입력은 하나라 거슬러 올라가는 길도
    // 하나다.
    Result<void> DropRerouteCycles() noexcept {
        Array<usize> upstream(allocator_);
        if (auto sized = upstream.TryResize(items_.Size()); !sized) {
            return sized;
        }

        for (usize& source : upstream) {
            source = IndexNone;
        }

        for (PasteEdge& edge : edges_) {
            if (!edge.fits || !registry_.IsReroute(NodeOf(items_[edge.to]).type)) {
                continue;
            }

            usize current = edge.from;
            while (current != IndexNone && current != edge.to) {
                current = upstream[current];
            }

            if (current == edge.to) {
                edge.fits = false;
                continue;
            }

            upstream[edge.to] = edge.from;
        }

        return Result<void>::Success();
    }

    // 붙일 간선을 고르고 한쪽 끝을 잃은 노드(RequiresBothEnds)를 뺀다. 노드를 빼면 간선이 다시 줄
    // 수 있어 뺄 것이 없을 때까지 되풀이한다(되풀이마다 노드가 하나 이상 줄어 끝난다).
    Result<void> ChooseEdges() noexcept {
        bool changed = true;
        while (changed) {
            changed = false;
            if (auto selected = SelectEdges(); !selected) {
                return selected;
            }

            // 주인이 앞에 오는 순서로 보므로 빠진 노드의 하위 그래프에는 진단을 내지 않는다.
            auto filtered =
                FilterItems([this, &changed](const PasteItem& item) noexcept -> Result<bool> {
                    if (item.type == nullptr ||
                        !HasCapability(item.type->descriptor.capabilities,
                                       NodeCapabilities::RequiresBothEnds) ||
                        (item.incoming && item.outgoing)) {
                        return Result<bool>::Success(true);
                    }

                    changed = true;
                    auto warned = Warn(GraphPasteCode::MissingEnd, NodeOf(item).id,
                                       "node needs a link at both ends");
                    return warned ? Result<bool>::Success(false)
                                  : Result<bool>::Failure(warned.Error());
                });
            if (!filtered) {
                return filtered;
            }
        }

        for (const PasteNote& note : notes_) {
            const StringView message = note.code == GraphPasteCode::ExternalEdgeDropped
                                           ? StringView("external edge was not reconnected")
                                           : StringView("edge end node or pin was not pasted");
            if (auto warned = Warn(note.code, note.node, message); !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // 조각 간선은 두 끝이 남은 노드이고 끝 핀이 맞을 때 새 id로 옮기고, 바깥 간선은 다시 이을 수
    // 있을 때만 남긴다. 진단의 노드 id는 조각 쪽 옛 id다(조각 간선은 빠진 끝).
    Result<void> SelectEdges() noexcept {
        internal_.Clear();
        external_.Clear();
        notes_.Clear();
        for (PasteItem& item : items_) {
            item.incoming = false;
            item.outgoing = false;
        }

        for (const PasteEdge& edge : edges_) {
            if (!graphs_[edge.graph].kept) {
                continue;
            }

            const bool from = edge.from != IndexNone && items_[edge.from].kept;
            const bool to = edge.to != IndexNone && items_[edge.to].kept;
            if (!from || !to || !edge.fits) {
                const Guid missing = from ? edge.source->toNode : edge.source->fromNode;
                if (auto noted =
                        notes_.TryPushBack(PasteNote{GraphPasteCode::EdgeDropped, missing});
                    !noted) {
                    return noted;
                }

                continue;
            }

            if (auto added = internal_.TryPushBack(&edge); !added) {
                return added;
            }

            items_[edge.from].outgoing = true;
            items_[edge.to].incoming = true;
        }

        const bool reconnect =
            IsSameDocument() && schema_ != nullptr && schema_->AllowExternalEdgeReconnect();
        for (const GraphEdge& edge : fragment_.externalEdges) {
            auto kept = reconnect ? Reconnect(edge) : Result<bool>::Success(false);
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }

            if (!kept.Value()) {
                // 조각에 있던 끝이다. 그 노드가 빠졌어도 조각 쪽을 적는다.
                const Guid inside =
                    ItemIn(FragmentRoot, edge.fromNode) != IndexNone ? edge.fromNode : edge.toNode;
                if (auto noted =
                        notes_.TryPushBack(PasteNote{GraphPasteCode::ExternalEdgeDropped, inside});
                    !noted) {
                    return noted;
                }
            }
        }

        return Result<void>::Success();
    }

    // 조각을 복사한 문서에 붙이는지다.
    bool IsSameDocument() const noexcept {
        return !PasteIdZero(options_.targetAsset) && options_.targetAsset == fragment_.sourceAsset;
    }

    // 고른 노드 가운데 옛 id가 old인 남은 노드다.
    PasteItem* KeptItem(Guid old) noexcept {
        const usize index = ItemIn(FragmentRoot, old);
        return index != IndexNone && items_[index].kept ? &items_[index] : nullptr;
    }

    // 바깥 간선 하나를 다시 이을지 본다: 밖 끝 노드가 대상 그래프에 있고, 두 끝 핀이 지금 핀 목록에
    // 있으며, schema 판정이 Make여야 한다(바꾸기·변환은 기존 간선을 바꾸므로 하지 않는다 — 실행
    // 때도 Connect가 Make만 받는다).
    Result<bool> Reconnect(const GraphEdge& edge) noexcept {
        PasteItem* from = KeptItem(edge.fromNode);
        PasteItem* to = KeptItem(edge.toNode);
        if ((from == nullptr) == (to == nullptr)) {
            return Result<bool>::Success(false);
        }

        // 밖 끝의 핀은 대상 문서에서 센다. 조각 쪽 끝의 핀은 이미 있다(알 수 없는 종류는 잇지
        // 않는다).
        const Guid outsideId = from == nullptr ? edge.fromNode : edge.toNode;
        const PasteItem& inside = from != nullptr ? *from : *to;
        const GraphNode* outside = view_.FindNode(*target_, outsideId);
        if (outside == nullptr || inside.type == nullptr) {
            return Result<bool>::Success(false);
        }

        PinList outsidePins(allocator_);
        if (auto collected = registry_.CollectPins(document_, *target_, *outside, outsidePins);
            !collected) {
            return collected.Error() == ErrorCode::OutOfMemory
                       ? Result<bool>::Failure(collected.Error())
                       : Result<bool>::Success(false);
        }

        const PinList& fromPins = from != nullptr ? from->pins : outsidePins;
        const PinList& toPins = to != nullptr ? to->pins : outsidePins;
        const PinDescriptor* fromPin = fromPins.Find(edge.fromPin);
        const PinDescriptor* toPin = toPins.Find(edge.toPin);
        if (fromPin == nullptr || toPin == nullptr || fromPin->direction != PinDirection::Output ||
            toPin->direction != PinDirection::Input) {
            return Result<bool>::Success(false);
        }

        GraphEdge moved = edge;
        moved.order = 0;
        moved.fromNode = from != nullptr ? from->newId : edge.fromNode;
        moved.toNode = to != nullptr ? to->newId : edge.toNode;
        ConnectQuery query;
        query.graph = target_;
        query.from = PinRef{moved.fromNode, moved.fromPin};
        query.to = PinRef{moved.toNode, moved.toPin};
        query.fromPin = fromPin;
        query.toPin = toPin;
        query.toEdgeCount = CountEdges(moved.toNode, moved.toPin, false);
        query.fromEdgeCount = CountEdges(moved.fromNode, moved.fromPin, true);
        if (schema_->CanConnect(view_, query).action != ConnectAction::Make) {
            return Result<bool>::Success(false);
        }

        if (auto added = external_.TryPushBack(moved); !added) {
            return Result<bool>::Failure(added.Error());
        }

        if (from != nullptr) {
            from->outgoing = true;
        } else {
            to->incoming = true;
        }

        return Result<bool>::Success(true);
    }

    // 붙일 조각 간선을 새 id로 옮긴 것이다.
    GraphEdge Moved(const PasteEdge& edge) const noexcept {
        GraphEdge moved = *edge.source;
        moved.fromNode = items_[edge.from].newId;
        moved.toNode = items_[edge.to].newId;
        return moved;
    }

    // 붙여넣기 뒤 대상 그래프의 그 핀의 간선 수다(기존 간선 + 조각 간선 + 앞서 고른 바깥 간선).
    uint32 CountEdges(Guid node, Name pin, bool output) const noexcept {
        uint32 count = 0;
        const auto matches = [&](const GraphEdge& edge) noexcept {
            return output ? edge.fromNode == node && edge.fromPin == pin
                          : edge.toNode == node && edge.toPin == pin;
        };

        for (const GraphEdge& edge : target_->edges) {
            count += matches(edge) ? 1u : 0u;
        }

        for (const PasteEdge* edge : internal_) {
            count += edge->graph == FragmentRoot && matches(Moved(*edge)) ? 1u : 0u;
        }

        for (const GraphEdge& edge : external_) {
            count += matches(edge) ? 1u : 0u;
        }

        return count;
    }

    // 붙일 간선에 닿는가(값 없는 고아 핀을 남길지 — GI7).
    bool Touched(Guid node, Name key) const noexcept {
        const auto touches = [&](const GraphEdge& edge) noexcept {
            return (edge.fromNode == node && edge.fromPin == key) ||
                   (edge.toNode == node && edge.toPin == key);
        };

        for (const PasteEdge* edge : internal_) {
            if (touches(Moved(*edge))) {
                return true;
            }
        }

        for (const GraphEdge& edge : external_) {
            if (touches(edge)) {
                return true;
            }
        }

        return false;
    }

    // 붙일 것이 정해졌다. 옛 id → 새 id 표를 결과에 적는다.
    Result<void> MapIds() noexcept {
        for (const PasteItem& item : items_) {
            if (!item.kept) {
                continue;
            }

            const GraphIdMapping mapping{NodeOf(item).id, item.newId};
            Array<GraphIdMapping>& list =
                item.graph == FragmentRoot ? out_.nodes : out_.subgraphNodes;
            if (auto added = list.TryPushBack(mapping); !added) {
                return added;
            }
        }

        for (usize index = 1; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            if (auto added = out_.graphs.TryPushBack(GraphIdMapping{graph.head.id, graph.newId});
                !added) {
                return added;
            }
        }

        // 핀과 간선 판정에서 빠진 노드를 참조 표에서도 뺀다.
        return CollectMapping();
    }

    Result<void> EmitGraphs() noexcept {
        for (usize index = 1; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            const Graph& head = graph.head;
            if (auto added =
                    out_.commands.AddGraph(graph.newId, head.role, head.domainRole,
                                           graph.source->title.View(), items_[graph.owner].newId);
                !added) {
                return added;
            }
        }

        for (usize index = 1; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            const Graph& head = graph.head;
            if (!graph.kept || head.inputs.Size() + head.outputs.Size() == 0) {
                continue;
            }

            if (auto set = out_.commands.SetGraphBoundary(graph.newId, head.inputs.View(),
                                                          head.outputs.View());
                !set) {
                return set;
            }
        }

        return Result<void>::Success();
    }

    // 조각의 왼쪽 위다(없으면 붙이는 위치 그대로). 붙이지 못해 뺀 노드도 센다. 노드 하나가 빠져도
    // 남은 노드는 조각 전체가 놓였을 자리에 그대로 놓인다.
    Vec2 Origin() const noexcept {
        const auto placement = MeasureGraphFragment(fragment_, registry_);
        return placement ? placement->topLeft : options_.position;
    }

    // 도메인이 함께 붙는 노드 전체를 보고 속성을 고친다(GD-V147). 하위 그래프 안의 노드도 든다.
    // 다른 에셋에서 온 노드는 그 앞에 한 번 고친다(GD-V185). kept[i]가 nodes[i]의 것이다.
    Result<void> AdjustNodes(Span<const PasteItem* const> kept, Span<GraphNode> nodes) noexcept {
        if (schema_ == nullptr) {
            return Result<void>::Success();
        }

        const bool isForeign = !PasteIdZero(options_.targetAsset) &&
                               !PasteIdZero(fragment_.sourceAsset) &&
                               !(options_.targetAsset == fragment_.sourceAsset);
        if (isForeign) {
            if (auto adjusted = schema_->AdjustForeignNodes(
                    fragment_.sourceAsset, options_.targetAsset, allocator_, nodes);
                !adjusted) {
                return adjusted;
            }
        }

        Array<GraphIdMapping> ids(allocator_);
        Array<Guid> nodeGraphs(allocator_);
        for (const PasteItem* item : kept) {
            if (auto added = ids.TryPushBack(GraphIdMapping{NodeOf(*item).id, item->newId});
                !added) {
                return added;
            }

            if (auto added = nodeGraphs.TryPushBack(Guid(graphs_[item->graph].newId)); !added) {
                return added;
            }
        }

        Array<GraphPasteSubgraph> subgraphs(allocator_);
        for (usize index = 1; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            const PasteItem& owner = items_[graph.owner];
            if (auto added = subgraphs.TryPushBack(
                    GraphPasteSubgraph{.graph = graph.newId,
                                       .role = graph.head.role,
                                       .domainRole = graph.head.domainRole,
                                       .ownerNode = owner.newId,
                                       .ownerGraph = graphs_[owner.graph].newId});
                !added) {
                return added;
            }
        }

        const GraphPasteContext context{.graph = options_.graph,
                                        .isSourceGraph = IsSameDocument() &&
                                                         options_.graph == fragment_.sourceGraph,
                                        .ids = ids.View(),
                                        .nodeGraphs = nodeGraphs.View(),
                                        .subgraphs = subgraphs.View()};
        return schema_->AdjustPastedNodes(view_, context, ids_, allocator_, nodes);
    }

    Result<void> EmitNodes() noexcept {
        const Vec2 origin = Origin();
        offset_ = Vec2(options_.position.x - origin.x, options_.position.y - origin.y);
        Array<const PasteItem*> kept(allocator_);
        Array<GraphNode> nodes(allocator_);
        for (const PasteItem& item : items_) {
            if (!item.kept) {
                continue;
            }

            GraphNode node(allocator_);
            if (auto made = MakeNode(item, node); !made) {
                return made;
            }

            // 값 없는 고아 핀은 붙는 간선이 남지 않으면 뺀다(GI7).
            for (usize pin = node.retainedPins.Size(); pin > 0; --pin) {
                const RetainedPin& retained = node.retainedPins[pin - 1];
                if (retained.value.bytes.IsEmpty() && !Touched(node.id, retained.key)) {
                    if (auto removed = node.retainedPins.TryRemoveAt(pin - 1); !removed) {
                        return removed;
                    }
                }
            }

            if (auto added = kept.TryPushBack(&item); !added) {
                return added;
            }

            if (auto added = nodes.TryPushBack(Move(node)); !added) {
                return added;
            }
        }

        if (auto adjusted = AdjustNodes(kept.View(), nodes.View()); !adjusted) {
            return adjusted;
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            const PasteItem& item = *kept[index];
            const GraphNode& node = nodes[index];
            NodeLayout layout(allocator_);
            if (auto cloned = CloneNodeLayout(item.entry->layout, layout); !cloned) {
                return cloned;
            }

            layout.node = node.id;
            // 하위 그래프 안의 자리는 그대로다.
            if (item.graph == FragmentRoot) {
                layout.position =
                    Vec2(layout.position.x + offset_.x, layout.position.y + offset_.y);
            }

            if (auto inserted = out_.commands.InsertNode(graphs_[item.graph].newId, node, layout);
                !inserted) {
                return inserted;
            }
        }

        return Result<void>::Success();
    }

    Result<void> EmitEdges() noexcept {
        for (const PasteEdge* edge : internal_) {
            if (auto inserted = out_.commands.InsertEdge(graphs_[edge->graph].newId, Moved(*edge));
                !inserted) {
                return inserted;
            }
        }

        for (const GraphEdge& edge : external_) {
            if (auto connected = out_.commands.Connect(options_.graph, edge, true); !connected) {
                return connected;
            }
        }

        return Result<void>::Success();
    }

    Result<Guid> EmitComment(const CommentBox& source, Guid graph, Vec2 offset) noexcept {
        auto id = ids_.Next();
        if (!id) {
            return id;
        }

        CommentBox comment(allocator_);
        if (auto cloned = CloneCommentBox(source, comment); !cloned) {
            return Result<Guid>::Failure(cloned.Error());
        }

        comment.id = id.Value();
        comment.position = Vec2(source.position.x + offset.x, source.position.y + offset.y);
        if (auto added = out_.commands.AddComment(graph, comment); !added) {
            return Result<Guid>::Failure(added.Error());
        }

        return id;
    }

    Result<void> EmitComments() noexcept {
        for (const CommentBox& source : fragment_.comments) {
            auto id = EmitComment(source, options_.graph, offset_);
            if (!id) {
                return Result<void>::Failure(id.Error());
            }

            if (auto mapped = out_.comments.TryPushBack(GraphIdMapping{source.id, id.Value()});
                !mapped) {
                return mapped;
            }
        }

        for (usize index = 1; index < graphs_.Size(); ++index) {
            const PasteGraph& graph = graphs_[index];
            if (!graph.kept) {
                continue;
            }

            for (const CommentBox& source : graph.source->comments) {
                if (auto id = EmitComment(source, graph.newId, Vec2{}); !id) {
                    return Result<void>::Failure(id.Error());
                }
            }

            for (const Bookmark& bookmark : graph.source->bookmarks) {
                if (auto set = out_.commands.SetBookmark(graph.newId, bookmark); !set) {
                    return set;
                }
            }
        }

        return Result<void>::Success();
    }

    const GraphFragment& fragment_;
    const GraphDocument& document_;
    const NodeTypeRegistry& registry_;
    const GraphPasteOptions& options_;
    GraphIdSource& ids_;
    GraphPasteResult& out_;
    Allocator& allocator_;
    GraphReadView view_;
    const GraphSchema* schema_;
    const Graph* target_ = nullptr;
    FragmentIndex index_;
    // 고른 노드, 그 뒤로 하위 그래프의 노드(조각 순서)다.
    Array<PasteItem> items_;
    Array<PasteGraph> graphs_;
    // 하위 그래프 번호를 (주인, 역할) 순으로 늘어놓은 것이다.
    Array<uint32> byOwner_;
    Array<GraphIdMapping> mapping_;
    GraphDocument scratch_;
    Array<PasteEdge> edges_;
    Array<const PasteEdge*> internal_;
    Array<GraphEdge> external_;
    Array<PasteNote> notes_;
    Vec2 offset_;
};

} // namespace

Result<void> BuildPasteCommands(const GraphFragment& fragment, const GraphDocument& document,
                                const NodeTypeRegistry& registry, const GraphPasteOptions& options,
                                GraphIdSource& ids, GraphPasteResult& out) noexcept {
    out.commands.Clear();
    out.diagnostics.items.Clear();
    out.nodes.Clear();
    out.comments.Clear();
    out.graphs.Clear();
    out.subgraphNodes.Clear();
    PasteBuilder builder(fragment, document, registry, options, ids, out);
    return builder.Run();
}

} // namespace rocks::nodegraph
