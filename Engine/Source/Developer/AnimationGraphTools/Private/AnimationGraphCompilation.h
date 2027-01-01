#pragma once

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodePin.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationProgramTables.h>
#include <AnimationGraph/AnimationSystemError.h>
#include <AnimationGraphTools/AnimationGraphCompiler.h>
#include <AnimationGraphTools/AnimationGraphDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphFlatten.h>

namespace rocks {

struct AnimationGraphSourceMap;
struct AnimationSourceNode;

// 문서 하나의 컴파일이다(Docs/Design/AnimationGraph 13.7절). 한 번 쓰고 버린다.
//
// Report는 진단을 더하고 성공을 돌려준다. Run이 단계가 끝날 때마다 오류 진단이 있는지 보고 멈춘다.
// 단계의 함수가 실패를 돌려주는 것은 할당 실패처럼 문서와 상관없는 오류뿐이다.
//
// 상태 기계가 있으면 주 그래프, 상태 기계 그래프, 상태 그래프, 조건 그래프의 노드를 한 배열에 함께
// 둔다(16.5절). 노드의 id는 문서에서 겹치지 않는다. 상태의 자세는 상태 기계 노드의 숨은 입력이
// 된다.
class AnimationGraphCompilation {
public:
    AnimationGraphCompilation(const AnimationGraphCompileInput& input, Allocator& allocator,
                              nodegraph::GraphDiagnosticList& diagnostics) noexcept;

    Result<void> Run(Array<uint8>& out) noexcept;

    // Run이 낸 program의 대응표다. Run이 성공한 뒤에만 부른다. 오류: 할당 실패.
    Result<void> FillSourceMap(Span<const uint8> program,
                               AnimationGraphSourceMap& out) const noexcept;

private:
    using Code = AnimationGraphDiagnosticCode;

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    enum class Visit : uint8 {
        New,
        Done
    };

    enum class CycleKind : uint8 {
        None,
        Nodes,
        // 저장한 자세를 거친다.
        SavedPose
    };

    struct Pin {
        AnimationNodePin type;
        Name name;
    };

    // 입력 핀 하나와 거기에 들어오는 것이다.
    struct Input {
        // 노드의 핀 가운데 몇째인지다. 읽기 노드가 저장 노드를, 상태 기계가 상태의 자세를
        // 가리키는 숨은 입력이면 None이다.
        uint32 pin = None;
        // 값이나 자세를 주는 노드다. 없으면 None이다.
        uint32 source = None;
        Name sourcePin;
        // 주는 노드의 값 출력 가운데 몇째인지다. CheckInput이 채운다.
        uint32 output = 0;
        // 주는 노드가 없을 때 쓸 값이다(values_의 번호). CheckInput이 채운다.
        uint32 value = None;
        // 재경유 끝에 남은 값의 Record다. 없으면 비어 있다.
        Span<const uint8> rerouteValue;
        // 재경유로 이어졌지만 끝에 아무것도 없다.
        bool dangling = false;
    };

    // 재경유 사슬의 끝이다. source도 없고 dangling도 아니면 사슬이 순환한다.
    struct RerouteEnd {
        // 값이나 자세를 주는 노드다. 없으면 None이다.
        uint32 source = None;
        Name sourcePin;
        // 끝의 재경유에 이어진 것이 없다.
        bool dangling = false;
        // 끝의 재경유에 남은 값의 Record다. 없으면 비어 있다.
        Span<const uint8> value;
    };

    // 접히지 않은 그래프 하나다.
    struct Scope {
        // 문서의 그래프다.
        const nodegraph::Graph* source = nullptr;
        // 컴파일하는 그래프다. source이거나, 접힌 그래프를 편 사본이다.
        const nodegraph::Graph* graph = nullptr;
        AnimationGraphRole role = AnimationGraphRole::Main;
        // 주인 노드다. 주 그래프면 None이다.
        uint32 owner = None;
        // nodes_의 범위다.
        AnimationProgramRange nodes;
        // 그래프와 함께 생기는 노드다: Output, 입구, 조건 결과.
        uint32 result = None;
    };

    // 상태나 분기점이다.
    struct MachineState {
        uint32 node = None;
        Name name;
        bool isJunction = false;
        bool reachable = false;
        // 마지막으로 이 상태를 넣은 별칭이다(machineAliases_의 번호).
        uint32 alias = None;
        // machineOutgoing_의 범위다. 전이를 보는 순서다.
        AnimationProgramRange outgoing;
    };

    // 끄지 않은 전이다.
    struct MachineTransition {
        uint32 node = None;
        // 양 끝의 노드다. to는 별칭일 수 있다.
        uint32 from = None;
        uint32 to = None;
        // 목적지 상태다. 상태 기계 안에서 센 번호다.
        uint32 target = None;
        int64 priority = 0;
        bool automatic = false;
        // 조건이 참이어도 막힐 수 있다(onlyWhenActive, minTimeBeforeReentry).
        bool guarded = false;
        // 두 상태를 전이 그래프로 섞는다. 분기점으로 가는 전이는 섞지 않으므로 ResolveTarget이
        // 끈다.
        bool custom = false;
        // 이미 진단한 노드에 이어져 있다. 끝이 비어 있어도 따로 알리지 않는다.
        bool endReported = false;
    };

    struct MachineAlias {
        uint32 node = None;
        bool allStates = false;
        // aliasStates_의 범위다. 상태 기계 안에서 센 번호다.
        AnimationProgramRange states;
    };

    // 닿은 상태 기계다.
    struct Machine {
        uint32 node = None;
        // 상태 기계 그래프다(scopes_의 번호).
        uint32 scope = None;
        // machineStates_, machineTransitions_, machineAliases_의 범위다.
        AnimationProgramRange states;
        AnimationProgramRange transitions;
        AnimationProgramRange aliases;
        // 모든 상태를 가리키는 별칭들이 함께 쓰는 aliasStates_의 범위다.
        AnimationProgramRange allStates;
        // 입구가 가리키는 노드와, 상태 기계 안에서 센 번호다.
        uint32 entryNode = None;
        uint32 entry = None;
        // 입구가 이미 진단한 노드에 이어져 있다.
        bool entryReported = false;
        // 상태 기계 노드의 숨은 입력 가운데 상태의 것이 앞의 몇인지다. LinkMachineInputs가 채운다.
        uint32 stateInputs = 0;
        // 상태들의 자세가 함께 갖는 종류다. StateSpaceOf가 처음 부를 때 채운다.
        bool spaceFound = false;
        Optional<AnimationPoseSpace> stateSpace;
    };

    // 상태에서 전이가 나가는 것이다. 둘 다 상태 기계 안에서 센 번호다.
    struct MachineLink {
        uint32 state = 0;
        uint32 transition = 0;
    };

    // 문서의 노드 하나다.
    struct Node {
        const nodegraph::GraphNode* graph = nullptr;
        // 노드가 놓인 그래프다(scopes_의 번호).
        uint32 scope = 0;
        // 이 노드가 가진 그래프다(scopes_의 번호). 전이가 가진 전이 그래프는 따로 둔다.
        uint32 owned = None;
        uint32 transitionGraph = None;
        // 상태 기계 노드면 machines_의 번호다. 상태, 분기점, 전이, 별칭이면 상태 기계 안에서 센
        // 번호다.
        uint32 machineItem = None;
        // 끈 전이다. 진단하지 않고, 이어진 간선은 없는 것으로 본다.
        bool disabled = false;
        // Open이 확인한 노드만 갖는다.
        const AnimationNodeType* type = nullptr;
        // incoming_의 범위다.
        AnimationProgramRange edges;
        // pins_의 범위다.
        AnimationProgramRange pins;
        // inputs_의 범위다.
        AnimationProgramRange inputs;
        bool opened = false;
        bool reached = false;
        // ReportClash가 이미 알린 노드다.
        bool clashReported = false;
        // 순환에 든 노드다. CheckCycles가 채운다.
        CycleKind cycle = CycleKind::None;
        // 깊이 우선으로 도는 단계마다 New에서 시작한다.
        Visit visit = Visit::New;
        // 가리키는 클립이나 블렌드다(input_.assets의 번호). 자세가 에셋을 따르는 노드만 갖는다.
        // 여럿이면 마지막 것이고, 모두 같은 종류의 자세다.
        uint32 asset = None;
        Optional<AnimationPoseSpace> space;
        // 이 노드의 자세를 받는 입력의 수다.
        uint32 poseUses = 0;
        // 상수 노드의 값이다(values_의 번호).
        uint32 constant = None;
        // 파라미터 노드의 번호다.
        uint32 parameter = None;
        // 프로그램 표의 번호다.
        uint32 command = None;
        uint32 pose = None;
        uint32 transition = None;
        // 재경유 노드에서 사슬의 끝이다(rerouteEnds_의 번호). 아직 찾지 않았으면 None이다.
        uint32 rerouteEnd = None;
        // 값 노드의 첫 결과 자리다.
        uint32 firstResult = 0;
        // 마지막으로 이 명령을 필요 목록에 넣은 자세 노드나 조건 결과다.
        uint32 requiredBy = None;
        // 끝이 있는 재생이다. 자동 전이가 남은 시간을 묻는다(16.8절).
        bool playsToTheEnd = false;
        // 저장한 자세를 읽는 노드의 수와, CheckPlayers가 지금 상태에서 만난 수다.
        uint32 readers = 0;
        uint32 readersMet = 0;
    };

    struct Value {
        AnimationValueType type = AnimationValueType::Float;
        AnimationGraphValue value;
    };

    struct ConstantKey {
        AnimationValueType type = AnimationValueType::Float;
        AnimationValueSlot slot;

        friend bool operator==(const ConstantKey& left, const ConstantKey& right) noexcept {
            return left.type == right.type && left.slot == right.slot;
        }
    };

    struct ConstantKeyHash {
        uint64 operator()(const ConstantKey& key) const noexcept;
    };

    // 그래프 하나 안의 슬롯 이름이다.
    struct SlotKey {
        Name name;
        uint32 scope = None;

        friend bool operator==(const SlotKey& left, const SlotKey& right) noexcept {
            return left.name == right.name && left.scope == right.scope;
        }
    };

    struct SlotKeyHash {
        uint64 operator()(const SlotKey& key) const noexcept {
            return HashCombine(Hash<Name>()(key.name), key.scope);
        }
    };

    // 깊이 우선으로 돌 때 노드 하나의 자리다.
    struct Frame {
        uint32 node = None;
        // 다음에 볼 입력이다.
        uint32 next = 0;
    };

    // --- 준비와 끝 (AnimationGraphCompilation.cpp) ---
    Result<void> CheckDocument() noexcept;
    Result<void> CheckParameters() noexcept;
    Result<void> Flatten() noexcept;
    Result<void> AddScope(const nodegraph::Graph& graph, AnimationGraphRole role) noexcept;
    Result<void> IndexGraph() noexcept;
    Result<void> IndexEdges() noexcept;
    Result<void> FindRoots() noexcept;
    Result<void> AddSavedPose(uint32 index) noexcept;
    Result<void> Write(Array<uint8>& out) noexcept;

    // --- 닿은 노드 모으기 (AnimationGraphCompileGather.cpp) ---
    Result<void> Gather() noexcept;
    // 종류, 버전, 속성, 핀을 확인한다. 틀렸으면 진단하고 type을 비워 둔다. 두 번째부터는 아무것도
    // 하지 않는다.
    Result<void> Open(uint32 index) noexcept;
    // 결과가 쓰는 노드로 적는다.
    Result<void> Reach(uint32 index) noexcept;
    Result<void> OpenInputs(uint32 index) noexcept;
    Result<void> OpenSavedPoseInput(uint32 index) noexcept;
    Result<void> FollowEdge(const nodegraph::GraphEdge& edge, Input& out) noexcept;
    Result<uint32> FindRerouteEnd(uint32 index) noexcept;
    // last가 놓인 재경유 고리의 노드 모두에 알린다.
    Result<void> ReportRerouteCycle(uint32 last) noexcept;
    Result<void> CheckCycles() noexcept;
    // members는 서로 닿는 노드 모두다(nodes_의 번호).
    void MarkCycle(Span<const uint32> members) noexcept;

    // --- 상태 기계 읽기 (AnimationGraphCompileMachines.cpp) ---
    // 상태 기계 그래프를 읽고, 상태와 조건의 결과를 닿은 것으로 적는다.
    Result<void> OpenMachine(uint32 index) noexcept;
    Result<void> OpenMachineItem(Machine& machine, uint32 index) noexcept;
    Result<void> OpenState(Machine& machine, uint32 index) noexcept;
    Result<void> OpenAlias(Machine& machine, uint32 index) noexcept;
    Result<void> OpenTransition(Machine& machine, uint32 index) noexcept;
    Result<void> ReachOwnedResult(uint32 index, AnimationGraphRole role) noexcept;
    // 이름을 읽어 used에 더한다. 같은 이름의 노드가 이미 있으면 둘 다 진단한다.
    Result<void> ReadMachineName(uint32 index, HashMap<Name, uint32>& used, Name& out) noexcept;
    // 별칭이 가리키는 상태를 찾는다. 상태를 모두 읽은 뒤에 부른다.
    Result<void> ResolveAlias(Machine& machine, uint32 index) noexcept;
    Result<void> ReadMachineEdge(Machine& machine, const nodegraph::GraphEdge& edge) noexcept;
    // 간선의 한쪽이 이미 진단한 노드일 때, 다른 쪽의 입구나 전이에 그 사실을 적는다.
    void MarkReportedEnd(Machine& machine, uint32 from, uint32 to) noexcept;
    Result<void> ResolveEntry(Machine& machine) noexcept;
    Result<void> ResolveTarget(const Machine& machine, MachineTransition& transition) noexcept;
    Result<void> ReachTransitionGraph(const Machine& machine,
                                      MachineTransition& transition) noexcept;
    Span<const uint32> SourcesOf(const Machine& machine,
                                 const MachineTransition& transition) const noexcept;
    Result<void> CollectOutgoing(const Machine& machine) noexcept;
    Result<void> AddLinks(const Machine& machine, uint32 transition) noexcept;
    Result<void> FindReachable(const Machine& machine) noexcept;
    // 모으기가 끝난 뒤에 상태의 자세를 상태 기계의 숨은 입력으로 잇는다.
    Result<void> LinkMachineInputs() noexcept;
    // 그래프의 결과 노드 result에 들어온 자세를 상태 기계의 숨은 입력으로 더한다.
    Result<void> AppendMachineInput(uint32 result) noexcept;

    // --- 동기 그룹 확인 (AnimationGraphCompileSync.cpp) ---
    // 동기 그룹의 이름, 역할, 마커 이름을 본다. 고칠 것이 있으면 진단하고 isValid를 끈다.
    Result<void> CheckSync(uint32 index, bool& isValid) noexcept;
    Result<void> CheckSyncPlayback(uint32 index, bool& isValid) noexcept;
    Result<void> CheckSyncValue(uint32 index, bool& isValid) noexcept;
    // 재생이 들어가지 않는 그룹을 읽는 전이와 값 노드를 경고한다.
    Result<void> CheckSyncGroups() noexcept;

    // --- 입력 pose와 그래프 부르기 (AnimationGraphCompileCalls.cpp) ---
    // 경로를 나누는 글자가 든 이름이면 진단하고 isValid를 끈다.
    Result<void> CheckPathName(uint32 index, Name pin, StringView name, bool& isValid) noexcept;
    Result<void> AddInputPose(uint32 index) noexcept;
    // 이름을 읽을 수 없거나 쓸 수 없으면 진단하고 isValid를 거짓으로 한다.
    Result<void> CheckCallName(uint32 index, bool& isValid) noexcept;
    Result<void> CheckCallPins(uint32 index) noexcept;
    Result<void> CheckAsset(uint32 index, uint32 asset) noexcept;
    Result<void> CheckUnusedAssets() noexcept;
    Result<void> CheckCallCount() noexcept;

    // --- 상태 기계 확인 (AnimationGraphCompileMachineChecks.cpp) ---
    // 노드를 확인해 상수를 안 뒤에 낼 수 있는 경고다.
    Result<void> CheckMachines() noexcept;
    Result<void> CheckConditions(const Machine& machine) noexcept;
    Result<void> CheckBlocked(const Machine& machine) noexcept;
    Result<void> CheckEntry(const Machine& machine) noexcept;
    Result<void> CheckPlayers(const Machine& machine) noexcept;
    Result<bool> HasPlayer(uint32 pose) noexcept;
    // 상태 값 노드가 적은 상태 기계와 상태가 있는지 본다.
    Result<void> CheckStateValue(uint32 index) noexcept;
    // owner의 조건이 상수면 그 값이다. owner는 전이나 분기점의 노드다.
    Optional<bool> ConstantCondition(uint32 owner) const noexcept;
    bool IsAlwaysTrue(const MachineTransition& transition) const noexcept;

    // --- 노드 확인 (AnimationGraphCompileNodes.cpp) ---
    Result<void> CheckNodes() noexcept;
    Result<void> CheckInput(uint32 index, Input& input) noexcept;
    Result<void> CheckSource(uint32 index, Input& input) noexcept;
    Result<void> CheckInputValue(uint32 index, Input& input) noexcept;
    Result<void> CheckParameter(uint32 index) noexcept;
    Result<void> CheckConstant(uint32 index) noexcept;
    Result<void> CheckReferences(uint32 index, bool& resolved) noexcept;
    Result<void> CheckNodeAssets(uint32 index, bool& missing) noexcept;
    // 이름을 읽을 수 없거나 비었으면 진단하고 named를 거짓으로 한다.
    Result<void> CheckSlot(uint32 index, bool& named) noexcept;
    Result<void> CheckRequestName(uint32 index, bool& named) noexcept;
    Result<void> CheckSettings(uint32 index) noexcept;
    Result<void> CheckPoseUses() noexcept;
    Result<void> CheckPoseSpaces() noexcept;
    // 전이 그래프 노드의 상태 기계에서 상태들의 자세가 갖는 종류다. 상태끼리 맞지 않으면 진단한다.
    Result<Optional<AnimationPoseSpace>> StateSpaceOf(uint32 index) noexcept;
    Result<uint32> AddValue(AnimationValueType type, const AnimationGraphValue& value) noexcept;
    // 프로그램에 적을 수 없을 만큼 긴 이름인지다.
    Result<bool> IsNameTooLong(Name name) const noexcept;

    // --- 표 만들기 (AnimationGraphCompileTables.cpp) ---
    Result<void> OrderPoses() noexcept;
    // OrderPoses가 at번째로 방문할 입력이다.
    const Input& InputToVisit(uint32 index, uint32 at) const noexcept;
    Result<void> BuildCommands() noexcept;
    Result<void> BuildPoses() noexcept;
    Result<void> BuildMachines() noexcept;
    Result<void> BuildMachine(const Machine& machine) noexcept;
    Result<void> BuildTransition(const MachineTransition& transition, uint32& nextInput) noexcept;
    // owner가 None이면 상수 거짓이다.
    Result<void> AppendCondition(uint32 owner, AnimationProgramCondition& out) noexcept;
    Result<void> AppendCommands(uint32 root) noexcept;
    Result<void> AppendCommand(uint32 index) noexcept;
    Result<void> AppendRequired(uint32 user, uint32 root) noexcept;
    Result<void> AppendInputs(uint32 index, AnimationProgramRange& out) noexcept;
    Result<void> AppendProperties(uint32 index, AnimationProgramRange& out) noexcept;
    Result<uint32> AppendNodeType(const AnimationNodeType& type) noexcept;
    Result<AnimationValueRef> AppendConstant(uint32 value) noexcept;
    Result<AnimationValueRef> ValueOf(const Input& input) noexcept;
    Result<void> ReportTooLarge() noexcept;

    // --- 대응표 (AnimationGraphCompileSources.cpp) ---
    AnimationSourceNode SourceOf(uint32 index) const noexcept;
    // 노드가 쓰는 블렌드의 번호다(그래프의 블렌드 안에서). 블렌드를 쓰지 않으면 비어 있다.
    Optional<uint32> BlendOf(uint32 index) const noexcept;
    Result<void> AddInputNames(uint32 index, AnimationGraphSourceMap& out) const noexcept;
    Result<void> AddMachineSources(const Machine& machine,
                                   AnimationGraphSourceMap& out) const noexcept;
    Result<void> AddValueSources(uint32 index, AnimationGraphSourceMap& out) const noexcept;

    // --- 도우미 ---
    uint32 IndexOf(Guid id) const noexcept;
    bool IsReroute(const Node& node) const noexcept;
    bool IsValueInput(uint32 index, const Input& input) const noexcept;
    bool IsPoseInput(uint32 index, const Input& input) const noexcept;
    void ResetVisits() noexcept;
    bool HasPin(uint32 index, Name name, bool input) const noexcept;

    AnimationNodeKind KindOf(uint32 index) const noexcept {
        return nodes_[index].type->kind;
    }

    // 노드가 가진 그래프의 결과 노드다. 그래프가 있는 것을 확인한 노드에만 쓴다.
    uint32 OwnedResultOf(uint32 index) const noexcept {
        return scopes_[nodes_[index].owned].result;
    }

    uint32 TransitionResultOf(uint32 index) const noexcept {
        return scopes_[nodes_[index].transitionGraph].result;
    }

    bool IsInTransitionGraph(uint32 index) const noexcept {
        return scopes_[nodes_[index].scope].role == AnimationGraphRole::Transition;
    }

    // 조건이나 전이 그래프에 있는 노드가 속한 상태 기계다(machines_의 번호). 그 그래프의 주인은
    // 상태 기계 그래프에 있고, 그 그래프의 주인이 상태 기계다.
    uint32 EnclosingMachineOf(uint32 index) const noexcept {
        const uint32 item = scopes_[nodes_[index].scope].owner;
        return nodes_[scopes_[nodes_[item].scope].owner].machineItem;
    }

    Span<MachineState> StatesOf(const Machine& machine) noexcept {
        return machineStates_.View().Slice(machine.states.first, machine.states.count);
    }

    Span<MachineTransition> TransitionsOf(const Machine& machine) noexcept {
        return machineTransitions_.View().Slice(machine.transitions.first,
                                                machine.transitions.count);
    }

    Span<const uint32> OutgoingOf(const MachineState& state) const noexcept {
        return machineOutgoing_.View().Slice(state.outgoing.first, state.outgoing.count);
    }

    Span<Input> InputsOf(uint32 index) noexcept {
        return inputs_.View().Slice(nodes_[index].inputs.first, nodes_[index].inputs.count);
    }

    Span<const Input> InputsOf(uint32 index) const noexcept {
        return inputs_.View().Slice(nodes_[index].inputs.first, nodes_[index].inputs.count);
    }

    Span<const Pin> PinsOf(uint32 index) const noexcept {
        return pins_.View().Slice(nodes_[index].pins.first, nodes_[index].pins.count);
    }

    Span<const uint8> PropertiesOf(uint32 index) const noexcept {
        return nodes_[index].graph->properties.bytes.View();
    }

    // node는 nodes_의 번호다. None이면 주 그래프의 진단이다.
    Result<void> Report(Code code, uint32 node, Name pin, StringView message,
                        nodegraph::GraphDiagnosticSeverity severity =
                            nodegraph::GraphDiagnosticSeverity::Error) noexcept;

    Result<void> Warn(Code code, uint32 node, StringView message) noexcept {
        return Report(code, node, Name(), message, nodegraph::GraphDiagnosticSeverity::Warning);
    }

    template <typename... Args>
    Result<void> ReportFormat(Code code, uint32 node, Name pin, StringView format,
                              const Args&... args) noexcept {
        StringBuilder<> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return Report(code, node, pin, message.View());
    }

    // 노드 여럿이 함께 만드는 문제를 관련된 노드 모두에 알린다. 노드는 id 순으로 보고 id는 만들 때
    // 정해지므로, 뒤에 본 것에만 알리면 같은 그래프라도 표시되는 노드가 달라진다(13.11절).
    // first는 먼저 본 노드다. 셋 이상이면 짝마다 부르고, 노드마다 한 번만 알린다.
    Result<void> ReportClash(Code code, uint32 first, uint32 second, StringView message,
                             nodegraph::GraphDiagnosticSeverity severity =
                                 nodegraph::GraphDiagnosticSeverity::Error) noexcept;

    // 이름이 같은 두 노드에 알린다. format의 자리 하나에 name을 넣는다.
    Result<void> ReportSameName(Code code, uint32 first, uint32 second, StringView format,
                                StringView name) noexcept;

    // 읽기에 실패했을 때 쓴다. 문서와 상관없는 오류는 그대로 돌려주고 나머지는 진단으로 바꾼다.
    Result<void> ReportUnless(ErrorCode error, Code code, uint32 node, Name pin,
                              StringView message) noexcept {
        return IsAnimationReadSystemError(error) ? Result<void>::Failure(error)
                                                 : Report(code, node, pin, message);
    }

    const AnimationGraphCompileInput& input_;
    Allocator& allocator_;
    nodegraph::GraphDiagnosticList& diagnostics_;
    NamePool& names_;
    bool hasErrors_ = false;

    // 첫 원소가 주 그래프다.
    Array<Scope> scopes_;
    // 접힌 그래프를 편 사본과, 옮긴 노드의 원래 그래프(노드 id 순)다. 자리를 미리 잡아 두어 사본의
    // 주소가 바뀌지 않는다.
    Array<nodegraph::Graph> flats_;
    Array<nodegraph::FlattenedNodeOwner> owners_;

    // scopes_의 순서로, 그래프마다 그 노드의 순서와 같다.
    Array<Node> nodes_;
    // nodes_의 번호를 노드 id 순으로 놓은 것이다.
    Array<uint32> byId_;
    // 간선을 받는 노드끼리 모은 것이다.
    Array<const nodegraph::GraphEdge*> incoming_;
    Array<Pin> pins_;
    // pins_의 글자를 갖는다(AnimationNodePinList::JoinText).
    Array<AnimationNodePinList> pinTexts_;
    Array<Input> inputs_;
    Array<RerouteEnd> rerouteEnds_;
    Array<Value> values_;
    HashMap<Name, uint32> parameters_;
    HashMap<Name, uint32> savedPoses_;
    HashMap<Name, uint32> inputPoses_;
    // 부르는 노드의 이름이다.
    HashMap<Name, uint32> calls_;
    HashMap<SlotKey, uint32, SlotKeyHash> slots_;
    // 재생이 들어가는 동기 그룹과 그 노드 하나다.
    HashMap<Name, uint32> syncGroups_;
    Array<AnimationReference> references_;
    // CheckAsset이 본 에셋이다(input_.assets의 순서).
    Array<bool> assetChecks_;
    // 주 그래프의 Output이다.
    uint32 output_ = None;

    Array<Machine> machines_;
    Array<MachineState> machineStates_;
    Array<MachineTransition> machineTransitions_;
    Array<MachineAlias> machineAliases_;
    Array<uint32> aliasStates_;
    Array<uint32> machineOutgoing_;
    // 상태 기계 노드다(nodes_의 번호).
    HashMap<Name, uint32> machineNames_;
    // 상태나 분기점 노드다(nodes_의 번호). 상태 기계 하나를 읽는 동안 쓴다.
    HashMap<Name, uint32> stateNames_;
    Array<MachineLink> links_;
    // 결과가 쓰는 노드다. 닿은 순서다.
    Array<uint32> reached_;
    // 자세 노드다. 받는 쪽이 앞이다.
    Array<uint32> poseOrder_;
    Array<Frame> stack_;

    AnimationProgramTables tables_;
    Array<const AnimationNodeType*> nodeTypes_;
    HashMap<ConstantKey, uint32, ConstantKeyHash> constants_;
    uint32 resultCount_ = 0;
    // 상수 거짓이다(values_의 번호). 처음 쓸 때 만든다.
    uint32 falseValue_ = None;
};

} // namespace rocks
