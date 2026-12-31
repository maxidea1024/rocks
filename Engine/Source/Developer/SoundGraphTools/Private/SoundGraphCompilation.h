#pragma once

#include "SoundGraphSharedInputs.h"

#include <Core/Algorithms.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCompiler.h>

// SoundGraph 문서 컴파일러 내부다(Docs/Design/AudioSystem 3.57.17절). 컴파일 단계는 기능별 파일에
// 나뉜다: SoundGraphCompiler.cpp(준비·분류·가지치기·실행), SoundGraphCompileValues.cpp(속성·값
// 읽기), SoundGraphCompileConflicts.cpp(노드 여럿이 만드는 오류 — 3.68.1절),
// SoundGraphCompileConnect.cpp(빌더 노드·출처·연결), SoundGraphCompilePatch.cpp(Patch 펼치기·경계
// 해석·진단 위치 — 3.57.46절).
namespace rocks::soundgraph::compile {

inline constexpr uint32 NoCompileNode = NumericLimits<uint32>::Max();
// Random Get 공유 범위 값이다(속성 sharedStateBehavior — 0 SameNode, 1 SameNodeInComposition,
// 2 SameData가 마지막).
inline constexpr int32 ArrayRandomSameNode = 0;
inline constexpr int64 ArrayRandomLastBehavior = 2;
// Super Oscillator voice 상한·마지막 모양(Square)이다.
inline constexpr int64 SuperOscillatorMaxVoices = 16;
inline constexpr int64 SuperOscillatorLastShape = 3;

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
    // 상수 노드의 값이다(빌더 테이블 번호 — literalReady일 때만).
    SoundValue literal;
    bool literalReady = false;
    // 들어오는 간선 구간(incoming_ 안)이다.
    uint32 firstEdge = 0;
    uint32 edgeCount = 0;
    // 이 노드를 담은 Patch 호출(calls_ 안 — 주 그래프면 NoCompileNode)이다.
    uint32 scope = NoCompileNode;
    // Patch 호출 노드면 그 호출(calls_ 안)이다.
    uint32 call = NoCompileNode;
};

// 핀 출처다(Reroute를 지난 노드 출력). node가 NoCompileNode이면 연결 없음이다.
struct PinSource {
    uint32 node = NoCompileNode;
    Name pin;
};

// 이어지지 않은 접은 그래프 경계 핀의 기본값이다(value가 null이면 없다).
struct BoundaryDefault {
    const nodegraph::PinValueEntry* value = nullptr;
    // 경계 핀의 타입 이름이다.
    Name type;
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
    // 변수 범위(Patch 호출 — 주 그래프면 NoCompileNode, 3.57.46절)다.
    uint32 scope = NoCompileNode;
    SoundPinType type = SoundPinType::Float;
    SoundValue initial;
    uint32 setNode = NoCompileNode;
    // Set 노드의 수와, 타입이나 처음 값이 다른 노드가 있는지다(ReportVariableConflicts).
    uint32 setCount = 0;
    bool mismatch = false;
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
    // Clip·WaveTableBank가 테이블에 없어 진단을 남겼다.
    Reported
};

// Patch 문서 하나(검사·평탄화·interface — Patch 에셋마다 한 번, 3.57.46절)다.
struct PatchDocument {
    explicit PatchDocument(Allocator& allocator) noexcept
        : flat(allocator), pins(allocator), problems(allocator) {
    }

    const nodegraph::Graph& View() const noexcept {
        return flattened ? flat : *main;
    }

    const SoundGraphPatchSource* source = nullptr;
    const nodegraph::Graph* main = nullptr;
    nodegraph::Graph flat;
    bool flattened = false;
    // 검사·평탄화를 지났다(거짓이면 PatchDocumentInvalid).
    bool valid = false;
    Array<SoundPatchInterfacePin> pins;
    Array<SoundPatchInterfaceProblem> problems;
};

// 펼친 Patch 호출 하나다.
struct PatchCall {
    // 호출 노드 색인·id·종류와 둘러싼 호출(calls_ 안 — 주 그래프면 NoCompileNode)이다.
    uint32 node = NoCompileNode;
    Guid id{};
    Name type;
    uint32 parent = NoCompileNode;
    uint32 depth = 0;
    // 부르는 Patch 에셋이다(공유 묶음 키 — 3.57.46절 f9b1).
    Guid asset{};
    // 펼친 Patch 문서다(펼치지 못했으면 null — 진단했다).
    const PatchDocument* document = nullptr;
    // 경계(boundaries_ 안 구간)다.
    uint32 firstBoundary = 0;
    uint32 boundaryCount = 0;
};

// Patch interface 경계 하나(호출의 입력·출력 키 — 사본 interface 노드 핀)다. 해석은 한 번이다.
struct PatchBoundary {
    Name key;
    SoundPinType type = SoundPinType::Float;
    bool output = false;
    uint32 node = NoCompileNode;
    Name pin;
    VariableResolve resolve = VariableResolve::Pending;
    ValueSource source;
};

// 사본 진단 하나(같은 위치·코드·문구는 한 번)다.
struct CopyDiagnostic {
    explicit CopyDiagnostic(Allocator& allocator) noexcept : message(allocator) {
    }

    Guid node{};
    uint32 code = 0;
    String message;
};

// 이미 낸 호출 노드 핀 진단(PatchPinMissing·RetainedPinConnected — 한 키에 하나)이다.
struct ReportedCallPin {
    uint32 node = 0;
    Name key;
    bool output = false;
};

inline bool IsVariableRole(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::VariableGet || role == SoundDocumentRole::VariableSet ||
           role == SoundDocumentRole::VariableGetDelayed;
}

inline bool HasLiteralValue(SoundPinType type) noexcept {
    return type != SoundPinType::Audio && type != SoundPinType::Trigger;
}

// 같은 변수의 처음 값이 같은가(타입이 쓰는 칸만).
inline bool SameVariableValue(const SoundValue& left, const SoundValue& right) noexcept {
    switch (left.type) {
    case SoundPinType::Float:
        return left.floatValue == right.floatValue;
    case SoundPinType::Int:
    case SoundPinType::Clip:
    case SoundPinType::String:
    case SoundPinType::WaveTableBank:
        return left.intValue == right.intValue;
    case SoundPinType::Bool:
        return left.boolValue == right.boolValue;
    case SoundPinType::Time:
        return left.timeValue == right.timeValue;
    default:
        // 배열은 빌더 테이블 번호(같은 값은 같은 번호 — 3.57.29절)다.
        return !IsSoundArrayType(left.type) || left.intValue == right.intValue;
    }
}

// 그래프 입력 노드가 내는 값의 타입이다.
inline SoundPinType InterfaceType(const SoundDocumentNodeType& type) noexcept {
    switch (type.role) {
    case SoundDocumentRole::OnPlay:
        return SoundPinType::Trigger;
    case SoundDocumentRole::StartTime:
        return SoundPinType::Time;
    default:
        return type.valueType;
    }
}

inline StringView InterfacePinName(const SoundDocumentNodeType& type) noexcept {
    switch (type.role) {
    case SoundDocumentRole::OnPlay:
        return SoundOnPlayPinName;
    case SoundDocumentRole::StartTime:
        return SoundStartTimePinName;
    default:
        return SoundInputValuePinName;
    }
}

inline bool IsInterfaceInput(SoundDocumentRole role) noexcept {
    return role == SoundDocumentRole::OnPlay || role == SoundDocumentRole::StartTime ||
           role == SoundDocumentRole::Input;
}

inline SoundGraphDiagnosticCode BuildDiagnosticCode(SoundGraphBuildCode code) noexcept {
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
    case SoundGraphBuildCode::TooManyWaveTableBanks:
        return SoundGraphDiagnosticCode::TooManyWaveTableBanks;
    default:
        return SoundGraphDiagnosticCode::InvalidSettings;
    }
}

inline StringView BuildDiagnosticMessage(SoundGraphBuildCode code) noexcept {
    switch (code) {
    case SoundGraphBuildCode::Cycle:
        return "The node is part of a cycle (use a Get Delayed variable node for feedback)";
    case SoundGraphBuildCode::DuplicateInputName:
        return "Another graph input has the same name";
    case SoundGraphBuildCode::ReservedInputName:
        return "The graph input name is reserved (OnPlay, OnFinished, StartTime)";
    case SoundGraphBuildCode::MissingOutput:
        return "The sound graph has no output format";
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
    case SoundGraphBuildCode::TooManyWaveTableBanks:
        return "The sound graph uses too many wave table banks";
    case SoundGraphBuildCode::SharedKeyMismatch:
        return "Nodes that share state have different types or settings";
    case SoundGraphBuildCode::DuplicateNodeKey:
        return "Two nodes have the same id";
    default:
        return "The runtime node rejected its settings or connection";
    }
}

// 프로그램의 한도를 넘은 오류인지다. 노드 하나의 잘못이 아니다.
inline bool IsLimitCode(SoundGraphBuildCode code) noexcept {
    switch (code) {
    case SoundGraphBuildCode::TooManyNodes:
    case SoundGraphBuildCode::TooManyInputs:
    case SoundGraphBuildCode::TooManyOutputs:
    case SoundGraphBuildCode::TooManyAddresses:
    case SoundGraphBuildCode::TooManyModulators:
    case SoundGraphBuildCode::TooManySignalBuses:
    case SoundGraphBuildCode::TooManyBeatClocks:
    case SoundGraphBuildCode::TooManyWaveTableBanks:
        return true;
    default:
        return false;
    }
}

class SoundGraphCompilation {
public:
    // patchMode면 문서를 Patch로 검사한다(CheckSoundGraphPatch — 프로그램을 만들지 않는다).
    SoundGraphCompilation(const SoundGraphCompileInput& input, Allocator& allocator,
                          nodegraph::GraphDiagnosticList& diagnostics,
                          bool patchMode = false) noexcept
        : input_(input), allocator_(allocator), diagnostics_(diagnostics), flat_(allocator),
          owners_(allocator), nodes_(allocator), order_(allocator), incoming_(allocator),
          links_(allocator), variables_(allocator), builder_(allocator), builderOrigins_(allocator),
          builderOrdinals_(allocator), valueOutputs_(allocator), copies_(allocator),
          copyScopes_(allocator), copyOrigins_(allocator), patchDocuments_(allocator),
          calls_(allocator), boundaries_(allocator), copyDiagnostics_(allocator),
          reportedPins_(allocator), sharedInputs_(allocator), reportedLimits_(allocator),
          patchMode_(patchMode) {
    }

    // probes가 있으면 성공했을 때 출력 핀의 출처를 채운다(3.60b.4절).
    Result<SharedPtr<const SoundGraphProgram>> Run(SoundGraphProbeTable* probes = nullptr) noexcept;

private:
    using Compiled = Result<SharedPtr<const SoundGraphProgram>>;

    // 펼치지 못한 접힌 그래프의 문제를 노드마다 적는다. asset은 그 문서의 에셋이다.
    Result<void> ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems,
                                       Guid asset) noexcept;
    Result<void> ReportAt(SoundGraphDiagnosticCode code,
                          nodegraph::GraphDiagnosticSeverity severity, Guid node, Name pin,
                          StringView message) noexcept;
    Result<void> Report(SoundGraphDiagnosticCode code, uint32 node, Name pin,
                        StringView message) noexcept;
    // scope 안 노드(id·종류)의 진단이다. 사본이면 가장 바깥 호출 노드 위치에 접두를 붙여 낸다.
    Result<void> ReportIn(SoundGraphDiagnosticCode code,
                          nodegraph::GraphDiagnosticSeverity severity, uint32 scope, Guid node,
                          Name type, Name pin, StringView message) noexcept;
    // --- Patch(SoundGraphCompilePatch.cpp) ---
    const nodegraph::GraphNode& NodeAt(uint32 index) const noexcept;
    Result<void> ExpandPatches() noexcept;
    Result<void> ExpandCall(uint32 index, uint32 parent, Array<Guid>& path) noexcept;
    Result<const PatchDocument*> LoadPatch(uint32 index, uint32 parent,
                                           const SoundGraphPatchSource& source) noexcept;
    Result<void> AddRootBoundaries() noexcept;
    Result<void> ReportPatchProblems(uint32 scope, Span<const SoundPatchInterfaceProblem> problems,
                                     const nodegraph::Graph& graph) noexcept;
    bool IsPatchInput(uint32 index) const noexcept;
    uint32 FindBoundary(uint32 scope, uint32 node, Name pin) const noexcept;
    uint32 FindCallBoundary(uint32 call, Name key, bool output) const noexcept;
    Result<bool> ResolvePatchInput(uint32 index, Name pin, ValueSource& out) noexcept;
    Result<bool> ResolveCallOutput(uint32 index, Name pin, ValueSource& out) noexcept;
    Result<bool> ReportCallPin(uint32 index, Name key, bool edge) noexcept;
    Result<void> CheckCallPins(uint32 index) noexcept;
    PinSource LinkSource(PinSource source) const noexcept;
    Guid SharedKeyOf(uint32 index) const noexcept;
    Result<void> LinkCallInputs(uint32 index) noexcept;
    Result<void> ConnectPatchOutputs() noexcept;
    Result<bool> ReadPinDefaultAs(uint32 index, Name key, SoundPinType type, SoundValue& out,
                                  SoundGraphDiagnosticCode code, StringView message) noexcept;
    // 기본값 하나를 type으로 읽는다. 진단의 자리는 노드 index다(NoCompileNode면 문서).
    Result<bool> ReadPinValue(const nodegraph::PinValueEntry& entry, SoundPinType type,
                              uint32 index, SoundValue& out, SoundGraphDiagnosticCode code,
                              StringView message) noexcept;
    Result<bool> Prepare() noexcept;
    Result<void> IndexNodes() noexcept;
    uint32 IndexOf(Guid id) const noexcept;
    Result<void> ClassifyNodes() noexcept;
    // --- 노드 여럿이 만드는 오류(SoundGraphCompileConflicts.cpp) ---
    Result<void> ReportDuplicateOutputs(Span<const uint32> outputs) noexcept;
    Result<void> ReportVariableConflicts() noexcept;
    Result<void> ReportNameConflicts() noexcept;
    uint32 DependencyVertex(const nodegraph::GraphEdge& edge) const noexcept;
    Result<void> ReportCycles() noexcept;
    Result<void> ReadConstant(uint32 index) noexcept;
    template <typename Properties>
    Result<void> ReadMaxDelayProperties(uint32 index) noexcept;
    Result<void> ReadArrayRandomProperties(uint32 index) noexcept;
    Result<void> ReadSuperOscillatorProperties(uint32 index) noexcept;
    Result<void> ReadClipPlayerProperties(uint32 index) noexcept;
    Result<void> ReadVariable(uint32 index) noexcept;
    Result<ValueRead> ReadValueFields(nodegraph::NodePropertyReader& reader, SoundPinType type,
                                      uint32 index, Name pin, SoundValue& out) noexcept;
    Result<ValueRead> ReadArrayValue(nodegraph::NodePropertyReader& reader, SoundPinType type,
                                     uint32 index, Name pin, SoundValue& out,
                                     bool finiteOnly) noexcept;
    Result<bool> ReadPinDefault(uint32 index, Name key, SoundPinType type,
                                SoundValue& out) noexcept;
    Result<bool> SourceOf(const PinSource& source, ValueSource& out) noexcept;
    Result<bool> ResolveVariable(uint32 variable) noexcept;
    Result<bool> ConvertSource(uint32 origin, Name pin, ValueSource& source,
                               SoundPinType to) noexcept;
    Result<bool> PassThroughNode(uint32 origin, ValueSource& source) noexcept;
    Result<void> FeedSource(uint32 origin, const ValueSource& source, uint32 toNode,
                            uint32 toPin) noexcept;
    Result<void> ConnectResolved(uint32 origin, Name pin, const ValueSource& source, uint32 toNode,
                                 uint32 toPin, SoundPinType toType) noexcept;
    Result<void> AddVariableDelayed(uint32 index) noexcept;
    Result<void> ConnectVariables() noexcept;
    Result<bool> Diagnosed(Result<void> reported) noexcept;
    const nodegraph::GraphEdge* FindIncoming(uint32 node, Name pin) const noexcept;
    PinSource Trace(const nodegraph::GraphEdge& edge) const noexcept;
    PinSource TraceSource(PinSource source) const noexcept;
    // --- 출력 핀의 출처(SoundGraphCompileProbes.cpp) ---
    PinSource FindDocumentSource(Guid node, Name pin, BoundaryDefault& unlinked) const noexcept;
    Result<void> AddBoundaryDefault(Guid node, Name pin, const BoundaryDefault& unlinked,
                                    SoundGraphProbeTable& table) noexcept;
    uint32 FindSharedInput(const nodegraph::GraphNode& node) const noexcept;
    Result<void> AddPinOrigin(Guid node, Name pin, Span<const uint32> executions,
                              SoundGraphProbeTable& table) noexcept;
    Result<void> CollectPinOrigins(const SoundGraphProgram& program,
                                   SoundGraphProbeTable& table) noexcept;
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
    Result<bool> ReadWaveTableBank(uint32 index, Name pin, Guid asset, SoundValue& out) noexcept;
    // key가 있으면 노드 키로 쓰고, 없으면 origin 노드에서 만든다(3.60b절).
    Result<uint32> AddBuilderNode(StringView runtimeId, const SoundNodeSettings& settings,
                                  uint32 origin, const Guid* key = nullptr) noexcept;
    Result<uint32> AddVariableNode(StringView runtimeId, const CompileVariable& variable,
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
    // 컴파일 노드마다 지금까지 만든 빌더 노드 수다(노드 키의 순번 — keepNodeKeys일 때만 채운다).
    Array<uint32> builderOrdinals_;
    // 값 출력 노드(문서 순서 — 3.57.44절 f7a1)다.
    Array<uint32> valueOutputs_;
    uint32 outputNode_ = NoCompileNode;
    uint32 errors_ = 0;
    Name rerouteIn_;
    // Patch 사본 노드·간선과 사본마다 호출(calls_ 안)이다(색인 = 주 그래프 노드 수 + 사본 위치).
    nodegraph::Graph copies_;
    Array<uint32> copyScopes_;
    // 사본 노드의 원래 노드 id(Patch 문서 안)다(공유 묶음 키 — 3.57.46절 f9b1).
    Array<Guid> copyOrigins_;
    Array<UniquePtr<PatchDocument>> patchDocuments_;
    Array<PatchCall> calls_;
    Array<PatchBoundary> boundaries_;
    Array<CopyDiagnostic> copyDiagnostics_;
    Array<ReportedCallPin> reportedPins_;
    // 주 그래프에서 합쳐 없앤 입력 노드다(남은 노드의 오류를 이 노드에도 낸다).
    Array<SharedInput> sharedInputs_;
    // 이미 낸 한도 초과 코드다(그래프 전체의 오류라 노드 없이 한 번 낸다).
    Array<SoundGraphDiagnosticCode> reportedLimits_;
    // Patch 모드 주 그래프의 interface 경계(boundaries_ 안 구간)다.
    uint32 rootFirst_ = 0;
    uint32 rootCount_ = 0;
    bool patchMode_ = false;
};

} // namespace rocks::soundgraph::compile
