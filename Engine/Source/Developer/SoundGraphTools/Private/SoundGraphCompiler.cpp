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
// Random Get 공유 범위의 마지막 값(SameData)이다.
constexpr int64 ArrayRandomLastBehavior = 2;
// Super Oscillator voice 상한·마지막 모양(Square)이다.
constexpr int64 SuperOscillatorMaxVoices = 16;
constexpr int64 SuperOscillatorLastShape = 3;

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
    // 변수 번호(Get·Set·Get Delayed — variables_ 안)다.
    uint32 variable = NoSoundSlot;
    // 상수 노드의 값이다(빌더 표 번호 — literalReady일 때만).
    SoundValue literal;
    bool literalReady = false;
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

// 핀에 이을 값의 출처다(빌더 노드 출력·그래프 입력·고정 값 — 변수 Get은 Set 값의 출처로 바뀐다).
enum class ValueSourceKind : uint8 {
    Literal,
    Node,
    Input
};

struct ValueSource {
    ValueSourceKind kind = ValueSourceKind::Literal;
    SoundPinType type = SoundPinType::Float;
    uint32 builderNode = NoSoundSlot;
    uint32 pin = 0;
    uint32 graphInput = NoSoundSlot;
    // Literal 값이다(Audio·Trigger는 무음·trigger 없음 — 잇지 않는다).
    SoundValue value;
};

enum class VariableResolve : uint8 {
    Pending,
    Resolving,
    Resolved,
    Failed
};

// 이름으로 묶은 변수 하나다(3.57.28절).
struct CompileVariable {
    Name name;
    SoundPinType type = SoundPinType::Float;
    SoundValue initial;
    uint32 setNode = NoCompileNode;
    VariableResolve resolve = VariableResolve::Pending;
    // 이 블록의 변수 값 출처다(Set 입력의 출처, Set 기본값, 없으면 처음 값).
    ValueSource source;
    // Get Delayed가 쓰는 store·delayed 빌더 노드와 그것을 만든 Get Delayed다.
    uint32 storeNode = NoSoundSlot;
    uint32 delayedNode = NoSoundSlot;
    uint32 delayedOrigin = NoCompileNode;
};

// 속성·핀 값 Record의 값 칸을 읽은 결과다.
enum class ValueRead : uint8 {
    Read,
    Invalid,
    // Clip이 clip 표에 없어 진단을 남겼다.
    Reported
};

bool IsVariableRole(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::VariableGet || role == SoundDocumentRole::VariableSet ||
           role == SoundDocumentRole::VariableGetDelayed;
}

bool HasLiteralValue(SoundPinType type) noexcept {
    return type != SoundPinType::Audio && type != SoundPinType::Trigger;
}

// 같은 변수의 처음 값이 같은가(타입이 쓰는 칸만).
bool SameVariableValue(const SoundValue& left, const SoundValue& right) noexcept {
    switch (left.type) {
    case SoundPinType::Float:
        return left.floatValue == right.floatValue;
    case SoundPinType::Int:
    case SoundPinType::Clip:
    case SoundPinType::String:
        return left.intValue == right.intValue;
    case SoundPinType::Bool:
        return left.boolValue == right.boolValue;
    case SoundPinType::Time:
        return left.timeValue == right.timeValue;
    default:
        // 배열은 빌더 표 번호(같은 값은 같은 번호 — 3.57.29절)다.
        return !IsSoundArrayType(left.type) || left.intValue == right.intValue;
    }
}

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
    case SoundGraphBuildCode::DuplicateOutputName:
        return SoundGraphDiagnosticCode::DuplicateOutputName;
    case SoundGraphBuildCode::TooManyOutputs:
        return SoundGraphDiagnosticCode::TooManyOutputs;
    case SoundGraphBuildCode::MissingValueOutput:
        return SoundGraphDiagnosticCode::UnconnectedValueOutput;
    case SoundGraphBuildCode::TooManyAddresses:
        return SoundGraphDiagnosticCode::TooManyAddresses;
    case SoundGraphBuildCode::TooManyModulators:
        return SoundGraphDiagnosticCode::TooManyModulators;
    case SoundGraphBuildCode::TooManySignalBuses:
        return SoundGraphDiagnosticCode::TooManySignalBuses;
    case SoundGraphBuildCode::TooManyBeatClocks:
        return SoundGraphDiagnosticCode::TooManyBeatClocks;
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
    case SoundGraphBuildCode::DuplicateOutputName:
        return "Another graph value output has the same name";
    case SoundGraphBuildCode::TooManyOutputs:
        return "The sound graph has too many value outputs";
    case SoundGraphBuildCode::MissingValueOutput:
        return "A graph value output is not connected";
    case SoundGraphBuildCode::TooManyAddresses:
        return "The sound graph has too many send/receive addresses";
    case SoundGraphBuildCode::TooManyModulators:
        return "The sound graph uses too many modulators or modulation parameters";
    case SoundGraphBuildCode::TooManySignalBuses:
        return "The sound graph uses too many signal buses";
    case SoundGraphBuildCode::TooManyBeatClocks:
        return "The sound graph uses too many beat clocks";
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
          links_(allocator), variables_(allocator), builder_(allocator), builderOrigins_(allocator),
          valueOutputs_(allocator) {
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
    template <typename Properties>
    Result<void> ReadMaxDelayProperties(uint32 index) noexcept;
    Result<void> ReadArrayRandomProperties(uint32 index) noexcept;
    Result<void> ReadSuperOscillatorProperties(uint32 index) noexcept;
    Result<void> ReadVariable(uint32 index) noexcept;
    Result<ValueRead> ReadValueFields(nodegraph::NodePropertyReader& reader, SoundPinType type,
                                      uint32 index, Name pin, SoundValue& out) noexcept;
    Result<ValueRead> ReadArrayValue(nodegraph::NodePropertyReader& reader, SoundPinType type,
                                     uint32 index, Name pin, SoundValue& out) noexcept;
    Result<bool> ReadPinDefault(uint32 index, Name key, SoundPinType type,
                                SoundValue& out) noexcept;
    Result<bool> SourceOf(const PinSource& source, ValueSource& out) noexcept;
    Result<bool> ResolveVariable(uint32 variable) noexcept;
    Result<bool> ConvertSource(uint32 origin, Name pin, ValueSource& source,
                               SoundPinType to) noexcept;
    Result<void> FeedSource(uint32 origin, const ValueSource& source, uint32 toNode,
                            uint32 toPin) noexcept;
    Result<void> ConnectResolved(uint32 origin, Name pin, const ValueSource& source, uint32 toNode,
                                 uint32 toPin, SoundPinType toType) noexcept;
    Result<void> AddVariableDelayed(uint32 index) noexcept;
    Result<void> ConnectVariables() noexcept;
    Result<bool> Diagnosed(Result<void> reported) noexcept;
    const nodegraph::GraphEdge* FindIncoming(uint32 node, Name pin) const noexcept;
    PinSource Trace(const nodegraph::GraphEdge& edge) const noexcept;
    Result<void> Prune() noexcept;
    Result<void> MarkKept(bool strip) noexcept;
    Result<void> AddGraphInput(uint32 index) noexcept;
    Result<void> AddRuntimeNode(uint32 index) noexcept;
    Result<void> ConnectRuntimeNode(uint32 index) noexcept;
    Result<void> ConnectOutput(uint32 index) noexcept;
    Result<void> ConnectValueOutput(uint32 index) noexcept;
    Result<void> ReadTransmitAddress(uint32 index) noexcept;
    Result<void> ReadModulation(uint32 index) noexcept;
    Result<void> ReadSignalBus(uint32 index) noexcept;
    Result<void> ReadBeatClock(uint32 index) noexcept;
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
    Array<CompileVariable> variables_;
    SoundGraphBuilder builder_;
    // 빌더 노드 번호 → 문서 노드 색인(변환 노드는 받는 노드)이다.
    Array<uint32> builderOrigins_;
    // 값 출력 노드(문서 순서 — 3.57.44절 f7a1)다.
    Array<uint32> valueOutputs_;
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

// 상수 값을 읽는다(런타임 노드 없이 받는 핀 기본값이 된다 — 3.57.29절).
Result<void> SoundGraphCompilation::ReadConstant(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundConstantProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The constant node properties cannot be read");
    }

    auto read =
        ReadValueFields(reader.Value(), node.document->valueType, index, Name(), node.literal);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Invalid) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The constant node properties cannot be read");
    }

    node.literalReady = read.Value() == ValueRead::Read;
    return Result<void>::Success();
}

// 지연 속성(최대 지연 초 — Delay·Stereo Delay·Grain Delay)을 설정 floats[0]에 둔다(런타임이
// [0.001, 1000]으로 자른다).
template <typename Properties>
Result<void> SoundGraphCompilation::ReadMaxDelayProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, node.node->properties.bytes.View(), GeneratedType<Properties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The delay node properties cannot be read");
    }

    auto value = reader.Value().ReadFloat("maxDelayTime", Properties{}.maxDelayTime);
    if (!value) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The delay node properties cannot be read");
    }

    node.settings.floats[0] = value.Value();
    return Result<void>::Success();
}

// Random Get 공유 범위(0–2)를 설정 ints[1]에 둔다(3.57.32절).
Result<void> SoundGraphCompilation::ReadArrayRandomProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundArrayRandomProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The random get node properties cannot be read");
    }

    auto value = reader.Value().ReadInteger("sharedStateBehavior",
                                            SoundArrayRandomProperties{}.sharedStateBehavior);
    if (!value || value.Value() < 0 || value.Value() > ArrayRandomLastBehavior) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The random get shared state behavior is out of range");
    }

    node.settings.ints[1] = static_cast<int32>(value.Value());
    return Result<void>::Success();
}

// Super Oscillator voice 수([1, 16]으로 자른다 — UE)·모양([0, 3] 밖은 오류)을 설정에
// 둔다(3.57.38절).
Result<void> SoundGraphCompilation::ReadSuperOscillatorProperties(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, node.node->properties.bytes.View(),
        GeneratedType<SoundSuperOscillatorProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The super oscillator properties cannot be read");
    }

    const SoundSuperOscillatorProperties defaults;
    auto voices = reader.Value().ReadInteger("voices", defaults.voices);
    auto shape = reader.Value().ReadInteger("waveshape", defaults.waveshape);
    if (!voices || !shape || shape.Value() < 0 || shape.Value() > SuperOscillatorLastShape) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The super oscillator waveshape is out of range");
    }

    const int64 count = voices.Value() < 1                          ? 1
                        : voices.Value() > SuperOscillatorMaxVoices ? SuperOscillatorMaxVoices
                                                                    : voices.Value();
    node.settings.ints[0] = static_cast<int32>(count);
    node.settings.ints[1] = static_cast<int32>(shape.Value());
    return Result<void>::Success();
}

Result<bool> SoundGraphCompilation::Diagnosed(Result<void> reported) noexcept {
    return reported ? Result<bool>::Success(false) : Result<bool>::Failure(reported.Error());
}

// 값 칸(floatValue·intValue·boolValue·timeValue·clipAsset — SoundPinValue·
// SoundGraphInputProperties·SoundVariableProperties 공통)을 type대로 읽는다. Audio·Trigger는 값이
// 없다(Read), String·배열은 아직 없다(Invalid).
Result<ValueRead> SoundGraphCompilation::ReadValueFields(nodegraph::NodePropertyReader& reader,
                                                         SoundPinType type, uint32 index, Name pin,
                                                         SoundValue& out) noexcept {
    out = SoundValue::Of(type);
    bool ok = true;
    switch (type) {
    case SoundPinType::Float: {
        auto read = reader.ReadFloat("floatValue", 0.0f);
        ok = static_cast<bool>(read);
        out.floatValue = ok ? read.Value() : 0.0f;
        break;
    }
    case SoundPinType::Int: {
        auto read = reader.ReadInteger("intValue", 0);
        ok = read && read.Value() >= NumericLimits<int32>::Min() &&
             read.Value() <= NumericLimits<int32>::Max();
        out.intValue = ok ? static_cast<int32>(read.Value()) : 0;
        break;
    }
    case SoundPinType::Bool: {
        auto read = reader.ReadBool("boolValue", false);
        ok = static_cast<bool>(read);
        out.boolValue = ok && read.Value();
        break;
    }
    case SoundPinType::Time: {
        auto read = reader.ReadDouble("timeValue", 0.0);
        ok = static_cast<bool>(read);
        out.timeValue = ok ? read.Value() : 0.0;
        break;
    }
    case SoundPinType::Clip: {
        auto read = reader.ReadGuid("clipAsset", Guid{});
        ok = static_cast<bool>(read);
        if (ok) {
            auto clip = ReadClip(index, pin, read.Value(), out);
            if (!clip) {
                return Result<ValueRead>::Failure(clip.Error());
            }

            if (!clip.Value()) {
                return Result<ValueRead>::Success(ValueRead::Reported);
            }
        }

        break;
    }
    case SoundPinType::String: {
        auto read = reader.ReadText("stringValue");
        ok = static_cast<bool>(read);
        if (ok && !read.Value().IsEmpty()) {
            auto added = builder_.AddString(read.Value());
            if (!added) {
                return Result<ValueRead>::Failure(added.Error());
            }

            out.intValue = static_cast<int32>(added.Value());
        }

        break;
    }
    case SoundPinType::Audio:
    case SoundPinType::Trigger:
        break;
    default:
        if (!IsSoundArrayType(type)) {
            ok = false;
            break;
        }

        return ReadArrayValue(reader, type, index, pin, out);
    }

    return Result<ValueRead>::Success(ok ? ValueRead::Read : ValueRead::Invalid);
}

// 배열 값(arrayValue 원소 struct 배열)을 읽어 빌더 배열 표에 더한다(빈 배열은 NoSoundArray).
Result<ValueRead> SoundGraphCompilation::ReadArrayValue(nodegraph::NodePropertyReader& reader,
                                                        SoundPinType type, uint32 index, Name pin,
                                                        SoundValue& out) noexcept {
    auto list =
        reader.OpenStructArray("arrayValue", GeneratedType<SoundArrayElementValue>::Schema());
    if (!list) {
        return list.Error() == ErrorCode::OutOfMemory
                   ? Result<ValueRead>::Failure(list.Error())
                   : Result<ValueRead>::Success(ValueRead::Invalid);
    }

    if (list.Value().Count() > MaxSoundGraphArray) {
        return Result<ValueRead>::Success(ValueRead::Invalid);
    }

    if (list.Value().Count() == 0) {
        return Result<ValueRead>::Success(ValueRead::Read);
    }

    Array<SoundValue> elements(allocator_);
    if (!elements.TryReserve(list.Value().Count())) {
        return Result<ValueRead>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < list.Value().Count(); ++at) {
        auto element = list.Value().Element(at);
        if (!element) {
            return element.Error() == ErrorCode::OutOfMemory
                       ? Result<ValueRead>::Failure(element.Error())
                       : Result<ValueRead>::Success(ValueRead::Invalid);
        }

        SoundValue value;
        auto read =
            ReadValueFields(element.Value(), SoundArrayElementType(type), index, pin, value);
        if (!read || read.Value() != ValueRead::Read) {
            return read;
        }

        (void)elements.TryPushBack(value);
    }

    auto added = builder_.AddArray(type, elements.View());
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory
                   ? Result<ValueRead>::Failure(added.Error())
                   : Result<ValueRead>::Success(ValueRead::Invalid);
    }

    out.intValue = static_cast<int32>(added.Value());
    return Result<ValueRead>::Success(ValueRead::Read);
}

// 변수 노드 속성을 읽어 이름으로 묶는다. 같은 이름은 타입·처음 값이 같아야 하고 Set은 하나다(UE).
Result<void> SoundGraphCompilation::ReadVariable(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    const SoundPinType type = node.document->valueType;
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundVariableProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The variable node properties cannot be read");
    }

    auto text = reader.Value().ReadText("name");
    SoundValue initial;
    auto read = ReadValueFields(reader.Value(), type, index, Name(), initial);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Reported) {
        return Result<void>::Success();
    }

    if (!text || read.Value() == ValueRead::Invalid) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The variable node properties cannot be read");
    }

    if (text.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::VariableEmptyName, index, Name(),
                      "The variable has no name");
    }

    auto name = input_.names.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    uint32 found = NoSoundSlot;
    for (uint32 variable = 0; variable < variables_.Size(); ++variable) {
        found = variables_[variable].name == name.Value() ? variable : found;
    }

    if (found == NoSoundSlot) {
        CompileVariable added;
        added.name = name.Value();
        added.type = type;
        added.initial = initial;
        if (!variables_.TryPushBack(added)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        found = static_cast<uint32>(variables_.Size() - 1);
    } else if (variables_[found].type != type ||
               !SameVariableValue(variables_[found].initial, initial)) {
        return Report(SoundGraphDiagnosticCode::VariableMismatch, index, Name(),
                      "Another node of this variable has a different type or initial value");
    }

    node.variable = found;
    if (node.document->role == SoundDocumentRole::VariableSet) {
        if (variables_[found].setNode != NoCompileNode) {
            return Report(SoundGraphDiagnosticCode::VariableMultipleSet, index, Name(),
                          "The variable already has a set node");
        }

        variables_[found].setNode = index;
    }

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

        if (role == SoundDocumentRole::ValueOutput) {
            if (!valueOutputs_.TryPushBack(index)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        if (IsVariableRole(role)) {
            if (auto read = ReadVariable(index); !read) {
                return read;
            }

            if (role == SoundDocumentRole::VariableGetDelayed) {
                // 같은 변수의 Get Delayed는 한 delayed 노드를 함께 쓴다(출력 핀 찾기용 설명).
                node.runtime = FindSoundNodeType(SoundVariableDelayedRuntimeId);
                node.settings.ints[0] = static_cast<int32>(node.document->valueType);
                if (node.runtime == nullptr) {
                    if (auto reported =
                            Report(SoundGraphDiagnosticCode::InvalidSettings, index, Name(),
                                   "The runtime node type is missing from this build");
                        !reported) {
                        return reported;
                    }
                }
            }

            continue;
        }

        if (role == SoundDocumentRole::Constant) {
            if (auto read = ReadConstant(index); !read) {
                return read;
            }

            continue;
        }

        if (role != SoundDocumentRole::Runtime) {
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

        if (node.document->properties == SoundDocumentProperties::Delay) {
            if (auto read = ReadMaxDelayProperties<SoundDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::StereoDelay) {
            if (auto read = ReadMaxDelayProperties<SoundStereoDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::GrainDelay) {
            if (auto read = ReadMaxDelayProperties<SoundGrainDelayProperties>(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::ArrayRandom) {
            if (auto read = ReadArrayRandomProperties(index); !read) {
                return read;
            }
        } else if (node.document->properties == SoundDocumentProperties::SuperOscillator) {
            if (auto read = ReadSuperOscillatorProperties(index); !read) {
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

    // 변수: Set → 같은 변수의 Get·Get Delayed(값이 Set 출처를 따른다 — 3.57.28절).
    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const CompileNode& node = nodes_[index];
        if (node.variable == NoSoundSlot || node.document->role == SoundDocumentRole::VariableSet) {
            continue;
        }

        const uint32 set = variables_[node.variable].setNode;
        if (set != NoCompileNode && !links_.TryPushBack(CompileLink{set, index})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto marked = MarkKept(false); !marked) {
        return marked;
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

    // 쿠킹 컴파일은 에디터 전용 노드 없이 다시 고른다(진단 없음 — 3.57.44절 f7a2).
    return input_.stripEditorOnly ? MarkKept(true) : Result<void>::Success();
}

// 그래프 입력에서 앞으로 닿는 노드, 출력(값 출력·효과 노드 포함)과 남은 노드에서 뒤로 닿는 노드를
// kept로 표시한다(links_는 Prune이 채운다). strip이면 에디터 전용 노드를 건너뛴다(앞으로 가지 않고
// 뒤로 가는 시작점도 아니다).
Result<void> SoundGraphCompilation::MarkKept(bool strip) noexcept {
    const auto stripped = [&](uint32 index) noexcept {
        return strip && nodes_[index].document != nullptr && nodes_[index].document->editorOnly;
    };

    for (CompileNode& node : nodes_) {
        node.kept = false;
    }

    Array<uint32> stack(allocator_);
    const auto visit = [&](bool forward) noexcept -> Result<void> {
        while (!stack.IsEmpty()) {
            auto top = stack.TryPopBack();
            const uint32 at = top.Value();
            for (const CompileLink& link : links_) {
                const uint32 from = forward ? link.from : link.to;
                const uint32 next = forward ? link.to : link.from;
                if (from == at && !nodes_[next].kept && !stripped(next)) {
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

    // 출력(값 출력·효과 노드 포함)과 남은 노드 모두에서 뒤로(남은 노드의 출처도 남긴다).
    nodes_[outputNode_].kept = true;
    for (const uint32 output : valueOutputs_) {
        nodes_[output].kept = true;
    }

    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        const SoundDocumentNodeType* document = nodes_[index].document;
        if (document != nullptr && document->sink && !stripped(index)) {
            nodes_[index].kept = true;
        }
    }

    for (uint32 index = 0; index < nodes_.Size(); ++index) {
        if (nodes_[index].kept && !stack.TryPushBack(index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return visit(false);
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
    SoundValue value;
    auto read = ReadValueFields(reader.Value(), document.valueType, index, Name(), value);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == ValueRead::Reported) {
        return Result<void>::Success();
    }

    if (!name || read.Value() == ValueRead::Invalid) {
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
    // 남은 Send·Receive만 주소 표에 넣는다(3.57.44절 f7b).
    if (node.document->properties == SoundDocumentProperties::Transmit) {
        if (auto read = ReadTransmitAddress(index); !read) {
            return read;
        }
    }

    // 모듈레이션 노드의 에셋 id를 칸 번호로 바꾼다(3.57.44절 f7c).
    if (node.document->properties == SoundDocumentProperties::Modulator ||
        node.document->properties == SoundDocumentProperties::MixModulators) {
        if (auto read = ReadModulation(index); !read) {
            return read;
        }
    }

    // 신호 버스 노드의 에셋 id를 칸 번호로 바꾼다(3.57.44절 f7d).
    if (node.document->properties == SoundDocumentProperties::SignalBus) {
        if (auto read = ReadSignalBus(index); !read) {
            return read;
        }
    }

    // BeatClock 노드의 시계 이름을 프로그램 이름 표 번호로 바꾼다(3.57.44절 f7e).
    if (node.document->properties == SoundDocumentProperties::BeatClock) {
        if (auto read = ReadBeatClock(index); !read) {
            return read;
        }
    }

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

// 출처 노드 핀의 값 출처다(false = 앞에서 진단한 노드거나 지금 진단함). 변수 Get은 그 변수의 이
// 블록 값 출처(Set 입력의 출처·Set 기본값·처음 값)로 바뀐다.
Result<bool> SoundGraphCompilation::SourceOf(const PinSource& source, ValueSource& out) noexcept {
    const CompileNode& from = nodes_[source.node];
    if (from.document == nullptr) {
        return Result<bool>::Success(false);
    }

    if (from.document->role == SoundDocumentRole::VariableGet) {
        if (from.variable == NoSoundSlot) {
            return Result<bool>::Success(false);
        }

        auto key = PinKey(SoundVariableValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        auto resolved = ResolveVariable(from.variable);
        if (!resolved || !resolved.Value()) {
            return resolved;
        }

        out = variables_[from.variable].source;
        return Result<bool>::Success(true);
    }

    if (from.document->role == SoundDocumentRole::Constant) {
        if (!from.literalReady) {
            return Result<bool>::Success(false);
        }

        auto key = PinKey(SoundConstantValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        out = ValueSource{};
        out.type = from.document->valueType;
        out.value = from.literal;
        return Result<bool>::Success(true);
    }

    if (from.graphInput != NoSoundSlot) {
        auto key = PinKey(InterfacePinName(*from.document));
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        if (!(key.Value() == source.pin)) {
            return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                    source.pin, "An edge starts at a pin the node no longer has"));
        }

        out = ValueSource{};
        out.kind = ValueSourceKind::Input;
        out.type = InterfaceType(*from.document);
        out.graphInput = from.graphInput;
        return Result<bool>::Success(true);
    }

    if (from.builderNode == NoSoundSlot) {
        // 앞 단계에서 진단한 노드다(모르는 종류·설정 오류).
        return Result<bool>::Success(false);
    }

    uint32 pin = 0;
    SoundPinType type = SoundPinType::Float;
    auto found = FindOutputPin(source.node, source.pin, pin, type);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Diagnosed(Report(SoundGraphDiagnosticCode::RetainedPinConnected, source.node,
                                source.pin, "An edge starts at a pin the node no longer has"));
    }

    out = ValueSource{};
    out.kind = ValueSourceKind::Node;
    out.type = type;
    out.builderNode = from.builderNode;
    out.pin = pin;
    return Result<bool>::Success(true);
}

// 변수의 이 블록 값 출처를 정한다(한 번 — UE Get은 Set의 Value 입력을 그대로 가리킨다). Set 입력이
// 다른 타입이면 변환 노드를 하나 넣는다(Set 값은 변수 타입이다). Set이 자기 변수 Get에 닿으면
// 순환이다(되먹임은 Get Delayed로).
Result<bool> SoundGraphCompilation::ResolveVariable(uint32 index) noexcept {
    CompileVariable& variable = variables_[index];
    switch (variable.resolve) {
    case VariableResolve::Resolved:
        return Result<bool>::Success(true);
    case VariableResolve::Failed:
        return Result<bool>::Success(false);
    case VariableResolve::Resolving:
        variable.resolve = VariableResolve::Failed;
        return Diagnosed(
            Report(SoundGraphDiagnosticCode::Cycle, variable.setNode, Name(),
                   "The variable value depends on itself (use Get Delayed for feedback)"));
    case VariableResolve::Pending:
        break;
    }

    variable.resolve = VariableResolve::Resolving;
    ValueSource source;
    source.type = variable.type;
    source.value = variable.initial;
    bool ok = true;
    if (variable.setNode != NoCompileNode) {
        auto key = PinKey(SoundVariableValuePinName);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        const nodegraph::GraphEdge* edge = FindIncoming(variable.setNode, key.Value());
        const PinSource traced = edge != nullptr ? Trace(*edge) : PinSource{};
        if (traced.node != NoCompileNode) {
            auto found = SourceOf(traced, source);
            if (!found) {
                return found;
            }

            ok = found.Value();
            if (ok && source.type != variable.type) {
                auto converted =
                    ConvertSource(variable.setNode, key.Value(), source, variable.type);
                if (!converted) {
                    return converted;
                }

                ok = converted.Value();
            }
        } else {
            SoundValue value;
            auto read = ReadPinDefault(variable.setNode, key.Value(), variable.type, value);
            if (!read) {
                return read;
            }

            source.value = read.Value() ? value : source.value;
        }
    }

    // 안쪽 순환 진단이 Failed로 바꿨을 수 있다.
    ok = ok && variable.resolve == VariableResolve::Resolving;
    variable.source = source;
    variable.resolve = ok ? VariableResolve::Resolved : VariableResolve::Failed;
    return Result<bool>::Success(ok);
}

// source를 to 타입으로 바꾸는 변환 노드를 넣는다(UE 자동 변환 노드). 변환이 없으면 TypeMismatch다.
Result<bool> SoundGraphCompilation::ConvertSource(uint32 origin, Name pin, ValueSource& source,
                                                  SoundPinType to) noexcept {
    if (!IsSoundConvertible(source.type, to)) {
        return Diagnosed(Report(SoundGraphDiagnosticCode::TypeMismatch, origin, pin,
                                "The pin types differ and no conversion exists"));
    }

    SoundNodeSettings settings;
    settings.ints[0] = static_cast<int32>(source.type);
    settings.ints[1] = static_cast<int32>(to);
    auto converter = AddBuilderNode(SoundConvertRuntimeId, settings, origin);
    if (!converter) {
        return Result<bool>::Failure(converter.Error());
    }

    if (converter.Value() == NoSoundSlot) {
        return Result<bool>::Success(false);
    }

    if (auto fed = FeedSource(origin, source, converter.Value(), 0); !fed) {
        return Result<bool>::Failure(fed.Error());
    }

    source = ValueSource{};
    source.kind = ValueSourceKind::Node;
    source.type = to;
    source.builderNode = converter.Value();
    return Result<bool>::Success(true);
}

// 같은 타입의 출처를 빌더 입력에 잇는다(Literal은 기본값 — Audio·Trigger는 잇지 않아 무음·trigger
// 없음이다).
Result<void> SoundGraphCompilation::FeedSource(uint32 origin, const ValueSource& source,
                                               uint32 toNode, uint32 toPin) noexcept {
    Result<void> fed = Result<void>::Success();
    switch (source.kind) {
    case ValueSourceKind::Node:
        fed = builder_.Connect(source.builderNode, source.pin, toNode, toPin);
        break;
    case ValueSourceKind::Input:
        fed = builder_.ConnectInput(source.graphInput, toNode, toPin);
        break;
    case ValueSourceKind::Literal:
        if (HasLiteralValue(source.type)) {
            fed = builder_.SetDefault(toNode, toPin, source.value);
        }

        break;
    }

    if (!fed) {
        return fed.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(fed.Error())
                                                     : ReportBuilderError(origin);
    }

    return Result<void>::Success();
}

Result<void> SoundGraphCompilation::ConnectResolved(uint32 origin, Name pin,
                                                    const ValueSource& source, uint32 toNode,
                                                    uint32 toPin, SoundPinType toType) noexcept {
    ValueSource fed = source;
    if (fed.type != toType) {
        auto converted = ConvertSource(origin, pin, fed, toType);
        if (!converted) {
            return Result<void>::Failure(converted.Error());
        }

        if (!converted.Value()) {
            return Result<void>::Success();
        }
    }

    return FeedSource(origin, fed, toNode, toPin);
}

Result<void> SoundGraphCompilation::ConnectPin(uint32 index, const nodegraph::GraphEdge& edge,
                                               uint32 toNode, uint32 toPin,
                                               SoundPinType toType) noexcept {
    const PinSource traced = Trace(edge);
    if (traced.node == NoCompileNode) {
        // 들어오는 간선이 없는 Reroute 사슬 — 연결 없음이다.
        return Result<void>::Success();
    }

    ValueSource source;
    auto found = SourceOf(traced, source);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    return ConnectResolved(index, edge.toPin, source, toNode, toPin, toType);
}

// Get Delayed가 쓰는 변수의 store·delayed 짝을 만든다(변수마다 한 번 — 같은 변수의 Get Delayed는
// 한 delayed 노드를 함께 쓴다).
Result<void> SoundGraphCompilation::AddVariableDelayed(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    if (node.variable == NoSoundSlot || node.runtime == nullptr) {
        return Result<void>::Success();
    }

    CompileVariable& variable = variables_[node.variable];
    if (variable.delayedNode == NoSoundSlot) {
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(variable.type);
        auto store = AddBuilderNode(SoundVariableStoreRuntimeId, settings, index);
        if (!store) {
            return Result<void>::Failure(store.Error());
        }

        auto delayed = AddBuilderNode(SoundVariableDelayedRuntimeId, settings, index);
        if (!delayed) {
            return Result<void>::Failure(delayed.Error());
        }

        if (store.Value() == NoSoundSlot || delayed.Value() == NoSoundSlot) {
            return Result<void>::Success();
        }

        variable.storeNode = store.Value();
        variable.delayedNode = delayed.Value();
        variable.delayedOrigin = index;
    }

    node.builderNode = variable.delayedNode;
    return Result<void>::Success();
}

// store 입력 ← 변수의 이 블록 값, delayed Initial ← 처음 값, delayed Stored ← store(지연 연결 —
// delayed가 먼저 돌아 직전 블록 값을 읽는다).
Result<void> SoundGraphCompilation::ConnectVariables() noexcept {
    auto key = PinKey(SoundVariableValuePinName);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    for (uint32 index = 0; index < variables_.Size(); ++index) {
        if (variables_[index].delayedNode == NoSoundSlot) {
            continue;
        }

        auto resolved = ResolveVariable(index);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        if (!resolved.Value()) {
            continue;
        }

        const CompileVariable& variable = variables_[index];
        const uint32 origin =
            variable.setNode != NoCompileNode ? variable.setNode : variable.delayedOrigin;
        if (auto stored = ConnectResolved(origin, key.Value(), variable.source, variable.storeNode,
                                          0, variable.type);
            !stored) {
            return stored;
        }

        ValueSource initial;
        initial.type = variable.type;
        initial.value = variable.initial;
        if (auto fed = FeedSource(variable.delayedOrigin, initial, variable.delayedNode, 0); !fed) {
            return fed;
        }

        auto linked = builder_.ConnectDelayed(variable.storeNode, 0, variable.delayedNode, 1);
        if (!linked) {
            return linked.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(linked.Error())
                       : ReportBuilderError(variable.delayedOrigin);
        }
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

// 입력 기본값 Record를 읽는다(true = 값 있음, false = 기본값 없음 또는 진단함).
Result<bool> SoundGraphCompilation::ReadPinDefault(uint32 index, Name key, SoundPinType type,
                                                   SoundValue& out) noexcept {
    const nodegraph::PinValueEntry* entry = nullptr;
    for (const nodegraph::PinValueEntry& value : nodes_[index].node->inputDefaults) {
        entry = value.pin == key ? &value : entry;
    }

    if (entry == nullptr) {
        return Result<bool>::Success(false);
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator_, entry->value.bytes.View(),
                                                      GeneratedType<SoundPinValue>::Schema());
    if (!reader && reader.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    ValueRead read = ValueRead::Invalid;
    if (reader && HasLiteralValue(type)) {
        auto fields = ReadValueFields(reader.Value(), type, index, key, out);
        if (!fields) {
            return Result<bool>::Failure(fields.Error());
        }

        read = fields.Value();
    }

    if (read == ValueRead::Reported) {
        return Result<bool>::Success(false);
    }

    if (read == ValueRead::Invalid) {
        // Audio·Trigger(값 없음)와 아직 없는 값 타입이다.
        return Diagnosed(Report(SoundGraphDiagnosticCode::InvalidPinValue, index, key,
                                "The input value cannot be read or the pin takes no value"));
    }

    return Result<bool>::Success(true);
}

Result<void> SoundGraphCompilation::ApplyDefault(uint32 index, uint32 pin, Name key,
                                                 SoundPinType type) noexcept {
    SoundValue value;
    auto read = ReadPinDefault(index, key, type, value);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value()) {
        return Result<void>::Success();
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

        ValueSource from;
        auto found = SourceOf(source, from);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        if (from.kind != ValueSourceKind::Node) {
            if (auto reported =
                    Report(SoundGraphDiagnosticCode::UnsupportedSource, index, key.Value(),
                           from.kind == ValueSourceKind::Input
                               ? StringView("A graph input cannot feed the graph output")
                               : StringView("A fixed value (a constant or a variable "
                                            "without a set value) cannot feed the graph "
                                            "output"));
                !reported) {
                return reported;
            }

            continue;
        }

        const SoundPinType expected = finished ? SoundPinType::Trigger : SoundPinType::Audio;
        Result<void> linked = Result<void>::Success();
        if (from.type != expected) {
            linked = Report(SoundGraphDiagnosticCode::TypeMismatch, index, key.Value(),
                            "The graph output pin takes a different type");
        } else {
            linked = finished ? builder_.ConnectFinished(from.builderNode, from.pin)
                              : builder_.ConnectOutput(pin, from.builderNode, from.pin);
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

// 값 출력 노드(이름 — SoundGraphOutputProperties)를 빌더 값 출력으로 더하고 Value 핀 출처를 잇는다
// (3.57.44절 f7a1). 출처는 런타임 노드 출력이어야 한다(채널 출력과 같은 규칙).
Result<void> SoundGraphCompilation::ConnectValueOutput(uint32 index) noexcept {
    const CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundGraphOutputProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The graph value output properties cannot be read");
    }

    auto name = reader.Value().ReadText("name");
    if (!name) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The graph value output properties cannot be read");
    }

    if (name.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyOutputName, index, Name(),
                      "The graph value output has no name");
    }

    auto key = PinKey(SoundValueOutputPinName);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    const nodegraph::GraphEdge* edge = FindIncoming(index, key.Value());
    const PinSource source = edge != nullptr ? Trace(*edge) : PinSource{};
    if (source.node == NoCompileNode) {
        return Report(SoundGraphDiagnosticCode::UnconnectedValueOutput, index, key.Value(),
                      "The graph value output has no source");
    }

    ValueSource from;
    auto found = SourceOf(source, from);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        return Result<void>::Success();
    }

    if (from.kind != ValueSourceKind::Node) {
        return Report(SoundGraphDiagnosticCode::UnsupportedSource, index, key.Value(),
                      "Only a node output can feed a graph value output");
    }

    if (from.type != node.document->valueType) {
        return Report(SoundGraphDiagnosticCode::TypeMismatch, index, key.Value(),
                      "The graph value output takes a different type");
    }

    auto added = builder_.AddValueOutput(name.Value(), node.document->valueType);
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    auto linked = builder_.ConnectValueOutput(added.Value(), from.builderNode, from.pin);
    if (!linked) {
        return linked.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(linked.Error())
                                                        : ReportBuilderError(index);
    }

    return Result<void>::Success();
}

// Send·Receive 주소(SoundTransmitProperties.address)를 빌더 주소 표 번호로 바꿔 settings.ints[1]에
// 둔다(3.57.44절 f7b). 빈 이름은 EmptyAddress다.
Result<void> SoundGraphCompilation::ReadTransmitAddress(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, node.node->properties.bytes.View(),
                                            GeneratedType<SoundTransmitProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The send/receive properties cannot be read");
    }

    auto address = reader.Value().ReadText("address");
    if (!address) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The send/receive properties cannot be read");
    }

    if (address.Value().IsEmpty()) {
        return Report(SoundGraphDiagnosticCode::EmptyAddress, index, Name(),
                      "The send/receive node has no address");
    }

    auto added =
        builder_.AddAddress(address.Value(), static_cast<SoundPinType>(node.settings.ints[0]));
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.settings.ints[1] = static_cast<int32>(added.Value());
    return Result<void>::Success();
}

// 모듈레이션 노드 속성의 에셋 id를 프로그램 칸 번호로 바꿔 settings.ints에 둔다(3.57.44절 f7c —
// Modulator Value ints[0], Mix ints[0]·ints[1]·매개변수 ints[2], id 0은 −1 = 없음). 표에 없는 id는
// UnresolvedModulator다.
Result<void> SoundGraphCompilation::ReadModulation(uint32 index) noexcept {
    constexpr StringView MixFields[] = {"firstAsset", "secondAsset", "parameterAsset"};
    constexpr uint32 MixParameterField = 2;
    CompileNode& node = nodes_[index];
    const bool mix = node.document->properties == SoundDocumentProperties::MixModulators;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes,
        mix ? GeneratedType<SoundMixModulatorsProperties>::Schema()
            : GeneratedType<SoundModulatorProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The modulation properties cannot be read");
    }

    const uint32 fields = mix ? static_cast<uint32>(sizeof(MixFields) / sizeof(MixFields[0])) : 1u;
    for (uint32 field = 0; field < fields; ++field) {
        auto asset =
            reader.Value().ReadGuid(mix ? MixFields[field] : StringView("modulatorAsset"), Guid{});
        if (!asset) {
            return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                          "The modulation properties cannot be read");
        }

        node.settings.ints[field] = -1;
        if (asset.Value() == Guid{}) {
            continue;
        }

        const Span<const Guid> table =
            mix && field == MixParameterField ? input_.modulationParameters : input_.modulators;
        for (usize slot = 0; slot < table.Size(); ++slot) {
            if (table[slot] == asset.Value()) {
                node.settings.ints[field] = static_cast<int32>(slot);
                break;
            }
        }

        if (node.settings.ints[field] < 0) {
            return Report(SoundGraphDiagnosticCode::UnresolvedModulator, index, Name(),
                          "The modulation asset is not in the sound graph modulation tables");
        }
    }

    return Result<void>::Success();
}

// 신호 버스 노드 속성의 에셋 id를 프로그램 칸 번호로 바꿔 settings.ints[1]에 둔다(3.57.44절 f7d —
// id 0은 −1 = 없음). 표에 없는 id는 UnresolvedSignalBus다.
Result<void> SoundGraphCompilation::ReadSignalBus(uint32 index) noexcept {
    constexpr uint32 BusSetting = 1;
    CompileNode& node = nodes_[index];
    node.settings.ints[BusSetting] = -1;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes, GeneratedType<SoundSignalBusProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The signal bus properties cannot be read");
    }

    auto asset = reader.Value().ReadGuid("busAsset", Guid{});
    if (!asset) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The signal bus properties cannot be read");
    }

    if (asset.Value() == Guid{}) {
        return Result<void>::Success();
    }

    for (usize slot = 0; slot < input_.signalBuses.Size(); ++slot) {
        if (input_.signalBuses[slot] == asset.Value()) {
            node.settings.ints[BusSetting] = static_cast<int32>(slot);
            return Result<void>::Success();
        }
    }

    return Report(SoundGraphDiagnosticCode::UnresolvedSignalBus, index, Name(),
                  "The signal bus asset is not in the sound graph signal bus table");
}

// BeatClock 노드 속성의 시계 이름을 프로그램 이름 표 번호로 바꿔 settings.ints[0]에 둔다(3.57.44절
// f7e — 빈 이름은 −1 = 없음). 표가 한도를 넘으면 TooManyBeatClocks다.
Result<void> SoundGraphCompilation::ReadBeatClock(uint32 index) noexcept {
    CompileNode& node = nodes_[index];
    node.settings.ints[0] = -1;
    const Span<const uint8> bytes = node.node->properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, bytes, GeneratedType<SoundBeatClockProperties>::Schema());
    if (!reader) {
        return reader.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                            "The beat clock properties cannot be read");
    }

    auto clock = reader.Value().ReadText("clock");
    if (!clock) {
        return Report(SoundGraphDiagnosticCode::InvalidProperties, index, Name(),
                      "The beat clock properties cannot be read");
    }

    if (clock.Value().IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = builder_.AddBeatClock(clock.Value());
    if (!added) {
        return added.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(added.Error())
                                                       : ReportBuilderError(index);
    }

    node.settings.ints[0] = static_cast<int32>(added.Value());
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

    // 모듈레이터·매개변수 칸도 입력 표 순서다(3.57.44절 f7c).
    if (input_.modulators.Size() > MaxSoundGraphModulators ||
        input_.modulationParameters.Size() > MaxSoundGraphModulationParameters) {
        if (auto reported = Report(SoundGraphDiagnosticCode::TooManyModulators, NoSoundSlot, Name(),
                                   BuildDiagnosticMessage(SoundGraphBuildCode::TooManyModulators));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < input_.modulators.Size(); ++slot) {
        (void)builder_.AddModulatorSlot();
    }

    for (usize slot = 0; slot < input_.modulationParameters.Size(); ++slot) {
        (void)builder_.AddModulationParameterSlot();
    }

    // 신호 버스 칸도 입력 표 순서다(3.57.44절 f7d).
    if (input_.signalBuses.Size() > MaxSoundGraphSignalBuses) {
        if (auto reported =
                Report(SoundGraphDiagnosticCode::TooManySignalBuses, NoSoundSlot, Name(),
                       BuildDiagnosticMessage(SoundGraphBuildCode::TooManySignalBuses));
            !reported) {
            return Compiled::Failure(reported.Error());
        }

        return Compiled::Failure(ErrorCode::InvalidArgument);
    }

    for (usize slot = 0; slot < input_.signalBuses.Size(); ++slot) {
        (void)builder_.AddSignalBusSlot();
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
        } else if (role == SoundDocumentRole::Runtime) {
            added = AddRuntimeNode(index);
        } else if (role == SoundDocumentRole::VariableGetDelayed) {
            added = AddVariableDelayed(index);
        }

        if (!added) {
            return Compiled::Failure(added.Error());
        }
    }

    for (uint32 position = 0; position < order_.Size(); ++position) {
        const uint32 index = order_[position];
        const CompileNode& node = nodes_[index];
        if (!node.kept || node.reroute || node.builderNode == NoSoundSlot ||
            node.document->role == SoundDocumentRole::VariableGetDelayed) {
            continue;
        }

        if (auto connected = ConnectRuntimeNode(index); !connected) {
            return Compiled::Failure(connected.Error());
        }
    }

    if (auto variables = ConnectVariables(); !variables) {
        return Compiled::Failure(variables.Error());
    }

    if (auto output = ConnectOutput(outputNode_); !output) {
        return Compiled::Failure(output.Error());
    }

    for (const uint32 output : valueOutputs_) {
        if (auto connected = ConnectValueOutput(output); !connected) {
            return Compiled::Failure(connected.Error());
        }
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
