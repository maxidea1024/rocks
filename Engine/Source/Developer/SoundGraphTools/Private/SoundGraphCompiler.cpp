#include <Core/Algorithms.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCompiler.h>

// SoundGraph 문서 컴파일러다(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph {

namespace {

constexpr uint32 NoCompileNode = NumericLimits<uint32>::Max();

// 평탄한 그래프의 노드 하나다.
struct CompileNode {
    const nodegraph::GraphNode* node = nullptr;
    const SoundDocumentNodeType* document = nullptr;
    const SoundNodeType* runtime = nullptr;
    SoundNodeSettings settings;
    bool reroute = false;
    bool kept = false;
    // 빌더 노드 번호(Runtime·Constant)다.
    uint32 builderNode = NoSoundSlot;
    // 그래프 입력 번호(OnPlay·StartTime·Input)다.
    uint32 graphInput = NoSoundSlot;
    // 들어오는 간선 구간(incoming_ 안)이다.
    uint32 firstEdge = 0;
    uint32 edgeCount = 0;
};

// 핀 출처다(Reroute를 지난 노드 출력). node가 NoCompileNode이면 연결 없음이다.
struct PinSource {
    uint32 node = NoCompileNode;
    Name pin;
};

// 가지치기용 노드 사이 연결이다(출처 → 받는 노드).
struct CompileLink {
    uint32 from = 0;
    uint32 to = 0;
};

// 그래프 입력 노드가 내는 값의 타입이다.
SoundPinType InterfaceType(const SoundDocumentNodeType& type) noexcept {
    switch (type.role) {
    case SoundDocumentRole::OnPlay:
        return SoundPinType::Trigger;
    case SoundDocumentRole::StartTime:
        return SoundPinType::Time;
    default:
        return type.valueType;
    }
}

StringView InterfacePinName(const SoundDocumentNodeType& type) noexcept {
    switch (type.role) {
    case SoundDocumentRole::OnPlay:
        return SoundOnPlayPinName;
    case SoundDocumentRole::StartTime:
        return SoundStartTimePinName;
    default:
        return SoundInputValuePinName;
    }
}

bool IsInterfaceInput(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::OnPlay || role == SoundDocumentRole::StartTime ||
           role == SoundDocumentRole::Input;
}

SoundGraphDiagnosticCode BuildDiagnosticCode(SoundGraphBuildCode code) noexcept {
    switch (code) {
    case SoundGraphBuildCode::Cycle:
        return SoundGraphDiagnosticCode::Cycle;
    case SoundGraphBuildCode::DuplicateInputName:
        return SoundGraphDiagnosticCode::DuplicateInputName;
    case SoundGraphBuildCode::ReservedInputName:
        return SoundGraphDiagnosticCode::ReservedInputName;
    case SoundGraphBuildCode::MissingOutput:
        return SoundGraphDiagnosticCode::MissingOutput;
    case SoundGraphBuildCode::TooManyNodes:
        return SoundGraphDiagnosticCode::TooManyNodes;
    case SoundGraphBuildCode::TooManyInputs:
        return SoundGraphDiagnosticCode::TooManyInputs;
    case SoundGraphBuildCode::TypeMismatch:
        return SoundGraphDiagnosticCode::TypeMismatch;
    default:
        return SoundGraphDiagnosticCode::InvalidSettings;
    }
}

StringView BuildDiagnosticMessage(SoundGraphBuildCode code) noexcept {
    switch (code) {
    case SoundGraphBuildCode::Cycle:
        return "The sound graph contains a cycle";
    case SoundGraphBuildCode::DuplicateInputName:
        return "Another graph input has the same name";
    case SoundGraphBuildCode::ReservedInputName:
        return "The graph input name is reserved (OnPlay, OnFinished, StartTime)";
    case SoundGraphBuildCode::MissingOutput:
        return "An output channel is not connected";
    case SoundGraphBuildCode::TooManyNodes:
        return "The sound graph has too many nodes";
    case SoundGraphBuildCode::TooManyInputs:
        return "The sound graph has too many inputs";
    case SoundGraphBuildCode::TypeMismatch:
        return "The value type does not match the pin";
    default:
        return "The runtime node rejected its settings or connection";
    }
}

class SoundGraphCompilation {
public:
    SoundGraphCompilation(const SoundGraphCompileInput& input, Allocator& allocator,
                          nodegraph::GraphDiagnosticList& diagnostics) noexcept
        : input_(input), allocator_(allocator), diagnostics_(diagnostics), flat_(allocator),
          owners_(allocator), nodes_(allocator), order_(allocator), incoming_(allocator),
          links_(allocator), builder_(allocator), builderOrigins_(allocator) {
    }

    Result<SharedPtr<const SoundGraphProgram>> Run() noexcept;

private:
    using Compiled = Result<SharedPtr<const SoundGraphProgram>>;

    Result<void> ReportAt(SoundGraphDiagnosticCode code,
                          nodegraph::GraphDiagnosticSeverity severity, Guid node, Name pin,
                          StringView message) noexcept;
    Result<void> Report(SoundGraphDiagnosticCode code, uint32 node, Name pin,
                        StringView message) noexcept;
    Result<bool> Prepare() noexcept;
    Result<void> IndexNodes() noexcept;
    uint32 IndexOf(Guid id) const noexcept;
    Result<void> ClassifyNodes() noexcept;
    Result<void> ReadConstant(uint32 index) noexcept;
    Result<void> ReadDelayProperties(uint32 index) noexcept;
    const nodegraph::GraphEdge* FindIncoming(uint32 node, Name pin) const noexcept;
    PinSource Trace(const nodegraph::GraphEdge& edge) const noexcept;
    Result<void> Prune() noexcept;
    Result<void> AddGraphInput(uint32 index) noexcept;
    Result<void> AddRuntimeNode(uint32 index) noexcept;
    Result<void> ConnectRuntimeNode(uint32 index) noexcept;
    Result<void> ConnectOutput(uint32 index) noexcept;
    Result<void> ConnectPin(uint32 index, const nodegraph::GraphEdge& edge, uint32 toNode,
                            uint32 toPin, SoundPinType toType) noexcept;
    Result<void> CheckRetainedEdges(uint32 index, const SoundNodeLayout& layout) noexcept;
    Result<void> ApplyDefault(uint32 index, uint32 pin, Name key, SoundPinType type) noexcept;
    Result<bool> ReadClip(uint32 index, Name pin, Guid asset, SoundValue& out) noexcept;
    Result<uint32> AddBuilderNode(StringView runtimeId, const SoundNodeSettings& settings,
                                  uint32 origin) noexcept;
    Result<bool> FindOutputPin(uint32 index, Name pin, uint32& outPin,
                               SoundPinType& outType) const noexcept;
    Result<void> ReportBuilderError(uint32 fallbackNode) noexcept;
    Result<Name> PinKey(StringView name) const noexcept;

    const SoundGraphCompileInput& input_;
    Allocator& allocator_;
    nodegraph::GraphDiagnosticList& diagnostics_;
    const nodegraph::Graph* main_ = nullptr;
    const nodegraph::Graph* graph_ = nullptr;
    nodegraph::Graph flat_;
    Array<nodegraph::FlattenedNodeOwner> owners_;
    Array<CompileNode> nodes_;
    // 노드 id 순 색인이다.
    Array<uint32> order_;
    // 노드마다 들어오는 간선(노드 색인 순 구간)이다.
    Array<const nodegraph::GraphEdge*> incoming_;
    Array<CompileLink> links_;
    SoundGraphBuilder builder_;
    // 빌더 노드 번호 → 문서 노드 색인(변환 노드는 받는 노드)이다.
    Array<uint32> builderOrigins_;
    uint32 outputNode_ = NoCompileNode;
    uint32 errors_ = 0;
    Name rerouteIn_;
};

Result<void> SoundGraphCompilation::ReportAt(SoundGraphDiagnosticCode code,
                                             nodegraph::GraphDiagnosticSeverity severity, Guid node,
                                             Name pin, StringView message) noexcept {
    Guid graph = main_ != nullptr ? main_->id : Guid{};
    for (const nodegraph::FlattenedNodeOwner& owner : owners_) {
        graph = owner.node == node ? owner.graph : graph;
    }

    errors_ += severity == nodegraph::GraphDiagnosticSeverity::Error ? 1 : 0;
    return diagnostics_.Add(severity, static_cast<uint32>(code), input_.asset, graph, node, pin,
                            message);
}

Result<void> SoundGraphCompilation::Report(SoundGraphDiagnosticCode code, uint32 node, Name pin,
                                           StringView message) noexcept {
    const Guid id = node < nodes_.Size() ? nodes_[node].node->id : Guid{};
    return ReportAt(code, nodegraph::GraphDiagnosticSeverity::Error, id, pin, message);
}

Result<Name> SoundGraphCompilation::PinKey(StringView name) const noexcept {
    // 핀 키는 등록 때 intern했다. 없으면 그 이름의 간선·값도 없다(None).
    auto found = input_.names.TryFind(name);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<Name>::Success(Name())
                                                    : Result<Name>::Failure(found.Error());
    }

    return found;
}

// 도메인·불변식·평탄화다. 문서 오류면 false다.
Result<bool> SoundGraphCompilation::Prepare() noexcept {
    const nodegraph::GraphDocument& document = input_.document;
    if (!(document.domain == input_.catalog.Domain())) {
        if (auto reported = ReportAt(SoundGraphDiagnosticCode::WrongDomain,
                                     nodegraph::GraphDiagnosticSeverity::Error, Guid{}, Name(),
                                     "The document domain is not Sound");
            !reported) {
            return Result<bool>::Failure(reported.Error());
        }

        return Result<bool>::Success(false);
    }

    nodegraph::GraphViolationList violations(allocator_);
    auto valid = nodegraph::ValidateGraphDocument(document, nullptr, input_.registry, allocator_,
                                                  violations);
    if (!valid) {
        if (valid.Error() != ErrorCode::InvalidArgument) {
            return Result<bool>::Failure(valid.Error());
        }

        ++errors_;
        auto appended =
            nodegraph::AppendViolationDiagnostics(violations, input_.asset, diagnostics_);
        return appended ? Result<bool>::Success(false) : Result<bool>::Failure(appended.Error());
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        main_ = graph.id == document.mainGraph ? &graph : main_;
    }

    if (main_ == nullptr) {
        // GI12가 막는다(검사를 지난 문서에는 주 그래프가 있다).
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    nodegraph::FlattenProblem problem;
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document, *main_, input_.names, flat_, owners_, problem);
    if (!flattened) {
        return Result<bool>::Failure(flattened.Error());
    }

    if (problem.kind != nodegraph::FlattenProblemKind::None) {
        const SoundGraphDiagnosticCode code =
            problem.kind == nodegraph::FlattenProblemKind::Disabled
                ? SoundGraphDiagnosticCode::CollapsedDisabled
            : problem.kind == nodegraph::FlattenProblemKind::MultipleEdges
                ? SoundGraphDiagnosticCode::CollapsedMultipleEdges
                : SoundGraphDiagnosticCode::CollapsedTooDeep;
        auto reported = ReportAt(code, nodegraph::GraphDiagnosticSeverity::Error, problem.node,
                                 Name(), "The collapsed node cannot be flattened");
        return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
    }

    graph_ = flattened.Value() ? &flat_ : main_;
    return Result<bool>::Success(true);
}

Result<void> SoundGraphCompilation::IndexNodes() noexcept {
    const usize count = graph_->nodes.Size();
    if (!nodes_.TryResize(count) || !order_.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        nodes_[index].node = &graph_->nodes[index];
        order_[index] = static_cast<uint32>(index);
    }

    algo::Sort(order_.View(), [&](uint32 left, uint32 right) noexcept {
        return GuidLess(nodes_[left].node->id, nodes_[right].node->id);
    });

    // 들어오는 간선을 받는 노드 색인 순으로 모은다(계수 정렬 — 같은 노드 안은 간선 순서).
    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        const uint32 to = IndexOf(edge.toNode);
        if (to == NoCompileNode) {
            // GI1이 막는다.
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++nodes_[to].edgeCount;
    }

    uint32 first = 0;
    for (CompileNode& node : nodes_) {
        node.firstEdge = first;
        first += node.edgeCount;
        node.edgeCount = 0;
    }

    if (!incoming_.TryResize(graph_->edges.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const nodegraph::GraphEdge& edge : graph_->edges) {
        CompileNode& node = nodes_[IndexOf(edge.toNode)];
        incoming_[node.firstEdge + node.edgeCount++] = &edge;
    }

    return Result<void>::Success();
}

uint32 SoundGraphCompilation::IndexOf(Guid id) const noexcept {
    const usize at =
        algo::LowerBound(order_.View(), id, [&](uint32 index, const Guid& key) noexcept {
            return GuidLess(nodes_[index].node->id, key);
        });
    return at < order_.Size() && nodes_[order_[at]].node->id == id ? order_[at] : NoCompileNode;
}

Result<void> SoundGraphCompilation::ReadConstant(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundConstantProperties>::Schema());
    bool ok = static_cast<bool>(reader);
    if (ok) {
        switch (node.document->valueType) {
        case SoundPinType::Float: {
            auto value = reader.Value().ReadFloat("floatValue", 0.0f);
            ok = static_cast<bool>(value);
            node.settings.floats[0] = ok ? value.Value() : 0.0f;
            break;
        }
        case SoundPinType::Int: {
            auto value = reader.Value().ReadInteger("intValue", 0);
            ok = value && value.Value() >= NumericLimits<int32>::Min() &&
                 value.Value() <= NumericLimits<int32>::Max();
            node.settings.ints[0] = ok ? static_cast<int32>(value.Value()) : 0;
            break;
        }
        default: {
            auto value = reader.Value().ReadBool("boolValue", false);
            ok = static_cast<bool>(value);
            node.settings.ints[0] = ok && value.Value() ? 1 : 0;
            break;
        }
        }
    }

    if (!ok) {
        if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The constant node properties cannot be read");
    }

    return Result<void>::Success();
}

// Delay 속성(최대 지연 초)을 설정 floats[0]에 둔다(런타임이 [0.001, 1000]으로 자른다).
Result<void> SoundGraphCompilation::ReadDelayProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundDelayProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The delay node properties cannot be read");
    }

    auto value = reader.Value().ReadFloat("maxDelayTime", SoundDelayProperties{}.maxDelayTime);
    if (!value) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The delay node properties cannot be read");
    }

    node.settings.floats[0] = value.Value();
    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ClassifyNodes() noexcept {
    uint32 outputs = 0;
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        CompileNode& node = nodes_[index];
        if (input_.registry.IsReroute(node.node->type)) {
            node.reroute = true;
            continue;
        }

        node.document = input_.catalog.Find(node.node->type);
        if (node.document == nullptr) {
            if (auto reported = Report(SoundGraphDiagnosticCode::UnknownNodeType, index, Name(),
                                       "The node type is not a sound graph node");
                !reported) {
                return reported;
            }

            continue;
        }

        if (node.node->typeSchemaVersion != SoundDocumentNodeVersion) {
            if (auto reported = Report(SoundGraphDiagnosticCode::NodeVersionMismatch, index, Name(),
                                       "The node version differs from this build (migrate first)");
                !reported) {
                return reported;
            }

            continue;
        }

        const SoundDocumentRole role = node.document->role;
        if (role == SoundDocumentRole::Output) {
            if (++outputs > 1) {
                if (auto reported = Report(SoundGraphDiagnosticCode::DuplicateOutput, index, Name(),
                                           "The sound graph has more than one output node");
                    !reported) {
                    return reported;
                }
            }

            outputNode_ = outputNode_ == NoCompileNode ? index : outputNode_;
            continue;
        }

        if (role != SoundDocumentRole::Runtime && role != SoundDocumentRole::Constant) {
            continue;
        }

        node.runtime = FindSoundNodeType(node.document->runtimeId);
        node.settings = node.document->settings;
        if (node.runtime == nullptr) {
            if (auto reported = Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                                       "The runtime node type is missing from this build");
                !reported) {
                return reported;
            }

            continue;
        }

        if (role == SoundDocumentRole::Constant) {
            if (auto read = ReadConstant(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::Delay) {
            if (auto read = ReadDelayProperties(index); !read) {
                return read;
            }
        }
    }

    if (outputNode_ == NoCompileNode) {
        return ReportAt(SoundGraphDiagnosticCode::MissingOutput,
                        nodegraph::GraphDiagnosticSeverity::Error, Guid{}, Name(),
                        "The sound graph has no output node");
    }

    return Result<void>::Success();
}

const nodegraph::GraphEdge* SoundGraphCompilation::FindIncoming(uint32 node,
                                                                Name pin) const noexcept {
    const CompileNode& entry = nodes_[node];
    for (uint32 edge = 0; edge < entry.edgeCount; ++edge) {
        if (incoming_[entry.firstEdge + edge]->toPin == pin) {
            return incoming_[entry.firstEdge + edge];
        }
    }

    return nullptr;
}

PinSource SoundGraphCompilation::Trace(const nodegraph::GraphEdge& edge) const noexcept {
    PinSource source{IndexOf(edge.fromNode), edge.fromPin};
    // Reroute 사슬은 순환이 없다(GI10). 노드 수만큼이면 끝난다.
    for (usize step = 0;
         step < nodes_.Size() && source.node != NoCompileNode && nodes_[source.node].reroute;
         ++step) {
        const nodegraph::GraphEdge* into = FindIncoming(source.node, rerouteIn_);
        source = into != nullptr ? PinSource{IndexOf(into->fromNode), into->fromPin} : PinSource{};
    }

    return source;
}

// 그래프 입력에서 닿거나 출력으로 닿는 노드와 그 출처만 남긴다(UE
// PruneNodesWithoutExternalDependency). 지운 노드는 Warning이다.
Result<void> SoundGraphCompilation::Prune() noexcept {
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].reroute || nodes_[index].document == nullptr) {
            continue;
        }

        for (uint32 edge = 0; edge < nodes_[index].edgeCount; ++edge) {
            const PinSource source = Trace(*incoming_[nodes_[index].firstEdge + edge]);
            if (source.node != NoCompileNode &&
                !links_.TryPushBack(CompileLink{source.node, index})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    Array<uint32> stack(allocator_);
    const auto visit = [&](bool forward) noexcept -> Result<void> {
        while (!stack.IsEmpty()) {
            auto top = stack.TryPopBack();
            const uint32 at = top.Value();
            for (const CompileLink& link : links_) {
                const uint32 from = forward ? link.from : link.to;
                const uint32 next = forward ? link.to : link.from;
                if (from == at && !nodes_[next].kept) {
                    nodes_[next].kept = true;
                    if (!stack.TryPushBack(next)) {
                        return Result<void>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }
        }

        return Result<void>::Success();
    };

    // 그래프 입력에서 앞으로.
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const SoundDocumentNodeType* document = nodes_[index].document;
        if (document != nullptr && IsInterfaceInput(document->role)) {
            nodes_[index].kept = true;
            if (!stack.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    if (auto forward = visit(true); !forward) {
        return forward;
    }

    // 출력과 남은 노드 모두에서 뒤로(남은 노드의 출처도 남긴다).
    nodes_[outputNode_].kept = true;
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].kept && !stack.TryPushBack(index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto backward = visit(false); !backward) {
        return backward;
    }

    for (uint32 position = 0; position < order_.Size(); ++position) {
        const CompileNode& node = nodes_[order_[position]];
        if (node.reroute || node.kept) {
            continue;
        }

        if (auto reported = ReportAt(SoundGraphDiagnosticCode::NodePruned,
                                     nodegraph::GraphDiagnosticSeverity::Warning, node.node->id,
                                     Name(), "The node does not reach a graph input or output");
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::ReadClip(uint32 index, Name pin, Guid asset,
                                             SoundValue& out) noexcept {
    out = SoundValue::Of(SoundPinType::Clip);
    if (asset == Guid{}) {
        return Result<bool>::Success(true);
    }

    // 프로그램 clip 칸은 입력 clip 표와 같은 순서라 번호가 그대로다.
    for (usize slot = 0; slot < input_.clips.Size(); ++slot) {
        if (input_.clips[slot] == asset) {
            out.intValue = static_cast<int32>(slot);
            return Result<bool>::Success(true);
        }
    }

    auto reported = Report(SoundGraphDiagnosticCode::UnresolvedClip, index, pin,
                           "The clip asset is not in the sound graph clip table");
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

Result<void> SoundGraphCompilation::AddGraphInput(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    const SoundDocumentNodeType& document = *node.document;
    if (document.role == SoundDocumentRole::OnPlay) {
        node.graphInput = SoundGraphOnPlayInput;
        return Result<void>::Success();
    }

    if (document.role == SoundDocumentRole::StartTime) {
        node.graphInput = SoundGraphStartTimeInput;
        return Result<void>::Success();
    }

    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundGraphInputProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The graph input properties cannot be read");
    }

    auto name = reader.Value().ReadText("name");
    SoundValue value = SoundValue::Of(document.valueType);
    bool ok = static_cast<bool>(name);
    switch (document.valueType) {
    case SoundPinType::Float: {
        auto read = reader.Value().ReadFloat("floatValue", 0.0f);
        ok = ok && read;
        value.floatValue = read ? read.Value() : 0.0f;
        break;
    }
    case SoundPinType::Int: {
        auto read = reader.Value().ReadInteger("intValue", 0);
        ok = ok && read && read.Value() >= NumericLimits<int32>::Min() &&
             read.Value() <= NumericLimits<int32>::Max();
        value.intValue = ok ? static_cast<int32>(read.Value()) : 0;
        break;
    }
    case SoundPinType::Bool: {
        auto read = reader.Value().ReadBool("boolValue", false);
        ok = ok && read;
        value.boolValue = read && read.Value();
        break;
    }
    case SoundPinType::Time: {
        auto read = reader.Value().ReadDouble("timeValue", 0.0);
        ok = ok && read;
        value.timeValue = read ? read.Value() : 0.0;
        break;
    }
    case SoundPinType::Clip: {
        auto read = reader.Value().ReadGuid("clipAsset", Guid{});
        ok = ok && read;
        if (ok) {
            auto clip = ReadClip(index, Name(), read.Value(), value);
            if (!clip) {
                return Result<void>::Failure(clip.Error());
            }

            if (!clip.Value()) {
                return Result<void>::Success();
            }
        }

        break;
    }
    default:
        break;
    }

    if (!ok) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The graph input properties cannot be read");
    }

    if (name.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyInputName, index, Name(),
                      "The graph input has no name");
    }

    auto added = builder_.AddInput(name.Value(), document.valueType, value);
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.graphInput = added.Value();
    return Result<void>::Success();
}

Result<uint32> SoundGraphCompilation::AddBuilderNode(StringView runtimeId,
                                                     const SoundNodeSettings& settings,
                                                     uint32 origin) noexcept {
    auto added = builder_.AddNode(runtimeId, settings);
    if (!added) {
        if (added.Error() == ErrorCode::OutOfMemory) {
            return Result<uint32>::Failure(added.Error());
        }

        auto reported = ReportBuilderError(origin);
        return reported ? Result<uint32>::Success(NoSoundSlot)
                        : Result<uint32>::Failure(reported.Error());
    }

    if (!builderOrigins_.TryPushBack(origin)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return added;
}

Result<void> SoundGraphCompilation::AddRuntimeNode(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto added = AddBuilderNode(node.document->runtimeId, node.settings, index);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    node.builderNode = added.Value();
    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::FindOutputPin(uint32 index, Name pin, uint32& outPin,
                                                  SoundPinType& outType) const noexcept {
    const CompileNode& node = nodes_[index];
    SoundNodeLayout layout;
    if (!node.runtime->describe(node.settings, layout)) {
        return Result<bool>::Success(false);
    }

    for (uint32 output = 0; output < layout.outputCount; ++output) {
        auto key = PinKey(layout.outputs[output].name);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (key.Value() == pin) {
            outPin = output;
            outType = layout.outputs[output].type;
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> SoundGraphCompilation::ConnectPin(uint32 index, const nodegraph::GraphEdge& edge,
                                               uint32 toNode, uint32 toPin,
                                               SoundPinType toType) noexcept {
    const PinSource source = Trace(edge);
    if (source.node == NoCompileNode) {
        // 들어오는 간선이 없는 Reroute 사슬 — 연결 없음이다.
        return Result<void>::Success();
    }

    const CompileNode& from = nodes_[source.node];
    if (from.document == nullptr ||
        (from.graphInput == NoSoundSlot && from.builderNode == NoSoundSlot)) {
        // 앞 단계에서 진단한 노드다(모르는 종류·설정 오류).
        return Result<void>::Success();
    }

    SoundPinType fromType = SoundPinType::Float;
    uint32 fromPin = 0;
    if (from.graphInput != NoSoundSlot) {
        auto key = PinKey(InterfacePinName(*from.document));
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node, source.pin,
                          "An edge starts at a pin the node no longer has");
        }

        fromType = InterfaceType(*from.document);
    } else {
        auto found = FindOutputPin(source.node, source.pin, fromPin, fromType);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            return Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node, source.pin,
                          "An edge starts at a pin the node no longer has");
        }
    }

    uint32 targetNode = toNode;
    uint32 targetPin = toPin;
    if (fromType != toType) {
        if (!IsSoundConvertible(fromType, toType)) {
            return Report(SoundGraphDiagnosticCode::TypeMismatch, index, edge.toPin,
                          "The pin types differ and no conversion exists");
        }

        // UE 자동 변환 노드처럼 변환 노드를 넣는다.
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(fromType);
        settings.ints[1] = static_cast<int32>(toType);
        auto converter = AddBuilderNode(SoundConvertRuntimeId, settings, index);
        if (!converter) {
            return Result<void>::Failure(converter.Error());
        }

        if (converter.Value() == NoSoundSlot) {
            return Result<void>::Success();
        }

        auto linked = builder_.Connect(converter.Value(), 0, toNode, toPin);
        if (!linked) {
            return linked.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(linked.Error())
                                                            : ReportBuilderError(index);
        }

        targetNode = converter.Value();
        targetPin = 0;
    }

    auto connected = from.graphInput != NoSoundSlot
                         ? builder_.ConnectInput(from.graphInput, targetNode, targetPin)
                         : builder_.Connect(from.builderNode, fromPin, targetNode, targetPin);
    if (!connected) {
        return connected.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(connected.Error())
                   : ReportBuilderError(index);
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::CheckRetainedEdges(uint32 index,
                                                       const SoundNodeLayout& layout) noexcept {
    const CompileNode& node = nodes_[index];
    for (uint32 edge = 0; edge < node.edgeCount; ++edge) {
        const Name pin = incoming_[node.firstEdge + edge]->toPin;
        bool current = false;
        for (uint32 input = 0; input < layout.inputCount && !current; ++input) {
            auto key = PinKey(layout.inputs[input].name);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            current = key.Value() == pin;
        }

        if (!current) {
            if (auto reported = Report(SoundGraphDiagnosticCode::RetainedPinConnected, index, pin,
                                       "An edge ends at a pin the node no longer has");
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ApplyDefault(uint32 index, uint32 pin, Name key,
                                                 SoundPinType type) noexcept {
    const nodegraph::PinValueEntry* entry = nullptr;
    for (const nodegraph::PinValueEntry& value : nodes_[index].node->inputDefaults) {
        entry = value.pin == key ? &value : entry;
    }

    if (entry == nullptr) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator_, entry->value.bytes.View(),
                                                      GeneratedType<SoundPinValue>::Schema());
    if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    SoundValue value = SoundValue::Of(type);
    bool ok = static_cast<bool>(reader);
    if (ok) {
        switch (type) {
        case SoundPinType::Float: {
            auto read = reader.Value().ReadFloat("floatValue", 0.0f);
            ok = static_cast<bool>(read);
            value.floatValue = ok ? read.Value() : 0.0f;
            break;
        }
        case SoundPinType::Int: {
            auto read = reader.Value().ReadInteger("intValue", 0);
            ok = read && read.Value() >= NumericLimits<int32>::Min() &&
                 read.Value() <= NumericLimits<int32>::Max();
            value.intValue = ok ? static_cast<int32>(read.Value()) : 0;
            break;
        }
        case SoundPinType::Bool: {
            auto read = reader.Value().ReadBool("boolValue", false);
            ok = static_cast<bool>(read);
            value.boolValue = ok && read.Value();
            break;
        }
        case SoundPinType::Time: {
            auto read = reader.Value().ReadDouble("timeValue", 0.0);
            ok = static_cast<bool>(read);
            value.timeValue = ok ? read.Value() : 0.0;
            break;
        }
        case SoundPinType::Clip: {
            auto read = reader.Value().ReadGuid("clipAsset", Guid{});
            ok = static_cast<bool>(read);
            if (ok) {
                auto clip = ReadClip(index, key, read.Value(), value);
                if (!clip) {
                    return Result<void>::Failure(clip.Error());
                }

                if (!clip.Value()) {
                    return Result<void>::Success();
                }
            }

            break;
        }
        default:
            // Audio·Trigger(값 없음)와 f3에 없는 값 타입이다.
            ok = false;
            break;
        }
    }

    if (!ok) {
        return Report(SoundGraphDiagnosticCode::InvalidPinValue, index, key,
                      "The input value cannot be read or the pin takes no value");
    }

    auto set = builder_.SetDefault(nodes_[index].builderNode, pin, value);
    if (!set) {
        return set.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(set.Error())
                                                     : ReportBuilderError(index);
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ConnectRuntimeNode(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    SoundNodeLayout layout;
    if (!node.runtime->describe(node.settings, layout)) {
        return Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                      "The runtime node rejected its settings");
    }

    if (auto retained = CheckRetainedEdges(index, layout); !retained) {
        return retained;
    }

    for (uint32 pin = 0; pin < layout.inputCount; ++pin) {
        auto key = PinKey(layout.inputs[pin].name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
        const bool traced = edge != nullptr && Trace(*edge).node != NoCompileNode;
        auto done = traced
                        ? ConnectPin(index, *edge, node.builderNode, pin, layout.inputs[pin].type)
                        : ApplyDefault(index, pin, key.Value(), layout.inputs[pin].type);
        if (!done) {
            return done;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ConnectOutput(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    if (auto format = builder_.SetOutputFormat(node.document->format); !format) {
        return format.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(format.Error())
                                                        : ReportBuilderError(index);
    }

    const uint32 channels = audio::ChannelCount(node.document->format);
    for (uint32 pin = 0; pin <= channels; ++pin) {
        const bool finished = pin == channels;
        auto key = PinKey(finished ? SoundOutputFinishedPinName : SoundOutputChannelPinNames[pin]);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
        const PinSource source = edge != nullptr ? Trace(*edge) : PinSource{};
        if (source.node == NoCompileNode) {
            // 연결 없는 채널은 Build가 MissingOutput으로 진단한다. OnFinished는 선택이다.
            continue;
        }

        const CompileNode& from = nodes_[source.node];
        if (from.document == nullptr || from.builderNode == NoSoundSlot) {
            if (from.graphInput == NoSoundSlot) {
                continue;
            }

            if (auto reported = Report(SoundGraphDiagnosticCode::UnsupportedSource, index,
                                       key.Value(), "A graph input cannot feed the graph output");
                !reported) {
                return reported;
            }

            continue;
        }

        uint32 fromPin = 0;
        SoundPinType fromType = SoundPinType::Float;
        auto found = FindOutputPin(source.node, source.pin, fromPin, fromType);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        const SoundPinType expected = finished ? SoundPinType::Trigger : SoundPinType::Audio;
        Result<void> linked = Result<void>::Success();
        if (!found.Value()) {
            linked = Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node, source.pin,
                            "An edge starts at a pin the node no longer has");
        } else if (fromType != expected) {
            linked = Report(SoundGraphDiagnosticCode::TypeMismatch, index, key.Value(),
                            "The graph output pin takes a different type");
        } else {
            linked = finished ? builder_.ConnectFinished(from.builderNode, fromPin)
                              : builder_.ConnectOutput(pin, from.builderNode, fromPin);
            if (!linked && linked.Error() != ErrorCode::OutOfMemory) {
                linked = ReportBuilderError(index);
            }
        }

        if (!linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ReportBuilderError(uint32 fallbackNode) noexcept {
    const SoundGraphBuildError& error = builder_.FirstError();
    const uint32 origin =
        error.node < builderOrigins_.Size() ? builderOrigins_[error.node] : fallbackNode;
    return Report(BuildDiagnosticCode(error.code), origin, Name(),
                  BuildDiagnosticMessage(error.code));
}

Result<SharedPtr<const SoundGraphProgram>> SoundGraphCompilation::Run() noexcept {
    if (!input_.catalog.IsRegistered()) {
        return Compiled::Failure(ErrorCode::NotFound);
    }

    auto rerouteIn = input_.names.TryIntern(nodegraph::ReroutePinIn);
    if (!rerouteIn) {
        return Compiled::Failure(rerouteIn.Error());
    }

    rerouteIn_ = rerouteIn.Value();
    // 프로그램 clip 표는 입력 표와 같은 순서의 PCM 없는 칸이다(쓰이지 않는 칸도 둔다 — 실행 때 같은
    // 수의 PCM으로 읽는다).
    for (usize slot = 0; slot < input_.clips.Size(); ++slot) {
        if (auto added = builder_.AddClipSlot(); !added) {
            return Compiled::Failure(added.Error());
        }
    }

    auto prepared = Prepare();
    if (!prepared) {
        return Compiled::Failure(prepared.Error());
    }

    if (!prepared.Value()) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    if (auto indexed = IndexNodes(); !indexed) {
        return Compiled::Failure(indexed.Error());
    }

    if (auto classified = ClassifyNodes(); !classified) {
        return Compiled::Failure(classified.Error());
    }

    if (errors_ != 0) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    if (auto pruned = Prune(); !pruned) {
        return Compiled::Failure(pruned.Error());
    }

    // 노드 id 순으로 빌더에 넣는다(그래프 입력 번호·빌더 노드 번호가 결정적이다).
    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        const CompileNode& node = nodes_[index];
        if (!node.kept || node.reroute) {
            continue;
        }

        const SoundDocumentRole role = node.document->role;
        Result<void> added = Result<void>::Success();
        if (IsInterfaceInput(role)) {
            added = AddGraphInput(index);
        } else if (role == SoundDocumentRole::Runtime || role == SoundDocumentRole::Constant) {
            added = AddRuntimeNode(index);
        }

        if (!added) {
            return Compiled::Failure(added.Error());
        }
    }

    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        const CompileNode& node = nodes_[index];
        if (!node.kept || node.reroute || node.builderNode == NoSoundSlot) {
            continue;
        }

        if (auto connected = ConnectRuntimeNode(index); !connected) {
            return Compiled::Failure(connected.Error());
        }
    }

    if (auto output = ConnectOutput(outputNode_); !output) {
        return Compiled::Failure(output.Error());
    }

    if (errors_ != 0) {
        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    SoundGraphBuildError error;
    auto built = builder_.Build(allocator_, error);
    if (!built) {
        if (built.Error() == ErrorCode::OutOfMemory) {
            return built;
        }

        const uint32 origin =
            error.node < builderOrigins_.Size() ? builderOrigins_[error.node] : outputNode_;
        if (auto reported = Report(BuildDiagnosticCode(error.code), origin, Name(),
                                   BuildDiagnosticMessage(error.code));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    return built;
}

} // namespace

Result<SharedPtr<const SoundGraphProgram>>
CompileSoundGraph(const SoundGraphCompileInput& input, Allocator& allocator,
                  nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    SoundGraphCompilation compilation(input, allocator, diagnostics);
    return compilation.Run();
}

} // namespace rocks::soundgraph
