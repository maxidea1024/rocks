#pragma once

#include "ControlRigCompileGraph.h"
#include "ControlRigCompileLibrary.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRig/ControlRigVariable.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigProgramTables.h>
#include <ControlRigTools/ControlRigAnyType.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigFunctionNodes.h>
#include <ControlRigTools/ControlRigNodePinList.h>
#include <ControlRigTools/ControlRigPinPath.h>
#include <ControlRigTools/ControlRigSourceNode.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

// 컴파일 한 번의 상태다(Docs/Design/ControlRig 8.7절). 단계의 순서는 Run에 있다. 한 번만 쓴다.
//
// 단계의 함수는 문서의 잘못을 진단으로 적고 성공을 돌려준다. 그 뒤에 이어 갈 수 없을 때만
// 진단을 적고 InvalidArgument로 끝낸다. 그 밖의 오류는 할당처럼 문서와 상관없는 것이다.
class ControlRigCompilation {
public:
    // 적은 진단이다. 열쇠는 Report가 만든다. 같은 library를 쓰는 컴파일들이 함께 쓰면 같은 것을 두
    // 번 적지 않는다.
    using Reported = HashMap<uint64, uint32>;

    ControlRigCompilation(ControlRigCompileLibrary& library, Reported& reported,
                          Allocator& allocator,
                          nodegraph::GraphDiagnosticList& diagnostics) noexcept;

    Result<void> Run(Array<uint8>& out) noexcept;

    // 어느 이벤트에서도 부르지 않는 함수 하나를 이벤트에서 부른 것처럼 컴파일해 본다(16.7절).
    // library는 Run이 성공한 것이다. 함수의 잘못은 모두 경고로 적고 성공한다. 오류: 할당처럼 문서와
    // 상관없는 것.
    //
    // 끝까지 검사했으면 함께 본 이 문서의 함수들을 checked의 끝에 더한다. 앞 단계에서 멈췄으면 부른
    // 함수의 잘못이 남아 있을 수 있어 더하지 않는다.
    Result<void> CheckFunction(Guid function, Array<Guid>& checked) noexcept;

    // Run이 성공한 뒤에 부른다.
    Result<void> FillSourceMap(Span<const uint8> program, ControlRigSourceMap& out) const noexcept;

private:
    using Code = ControlRigDiagnosticCode;
    using Kind = ControlRigFlowKind;

    static constexpr uint32 None = NumericLimits<uint32>::Max();
    // 분기와 If가 겹칠 수 있는 깊이다. 넘으면 컴파일러의 스택이 모자랄 수 있다.
    static constexpr uint32 MaxNesting = 128;

    // 값 연결 하나다. 노드마다 (핀, 성분) 차례이고, 전체의 연결이 성분보다 앞에 있다.
    struct Connection {
        uint32 pin = 0;
        RigValueComponent component = RigValueComponent::Whole;
        uint32 source = 0;
        uint32 sourcePin = 0;
        RigValueComponent sourceComponent = RigValueComponent::Whole;
        // 문서의 핀 이름이다.
        Name name;
    };

    // 노드의 핀마다 하나다.
    struct PinUse {
        // 이 출력을 읽는 연결이 있는지다.
        bool isRead = false;
        // 실행 출력이 가는 노드다.
        uint32 target = None;
    };

    // 그래프 하나의 노드들이 nodes_에서 차지하는 자리다. 주 그래프가 첫째이고, 함수는 부르는
    // 자리마다 하나다(16.6절).
    struct Scope {
        const ControlRigCompileGraph* graph = nullptr;
        uint32 firstNode = 0;
        // 아래는 함수에만 있다. 이 함수를 부르는 노드다.
        uint32 call = None;
        // Function Input과 Function Output이다. 뒤의 것은 없을 수 있다.
        uint32 input = None;
        uint32 output = None;
        // 지역 변수가 storages_에서 차지하는 자리다.
        uint32 firstLocal = 0;
        uint32 localCount = 0;
        // Function Output을 도는 블록이다. 돌지 않으면 None이다.
        uint32 outputBlock = None;
    };

    // 여러 노드가 읽고 쓰는 자리다. rig의 변수나 함수의 지역 변수다.
    struct Storage {
        Name name;
        RigOperand place;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        // 처음 값인 상수다. 틀린 변수면 비어 있고 그때 진단이 있다.
        RigOperand initial;
        bool isUsed = false;
    };

    enum class Visit : uint8 {
        New,
        Open,
        Done
    };

    struct Node {
        const nodegraph::GraphNode* graph = nullptr;
        const ControlRigCatalogNode* type = nullptr;
        uint32 scope = 0;
        // 함수를 부르는 노드가 펼친 scope다.
        uint32 callee = None;
        // 열지 못한 노드는 nullptr이다. 그때 진단이 있다.
        UniquePtr<ControlRigNodePinList> pins;
        uint32 firstConnection = 0;
        uint32 connectionCount = 0;
        uint32 firstUse = 0;
        // 실행 입력으로 들어오는 노드다.
        uint32 previous = None;
        // 이 노드를 도는 이벤트다. 실행 줄에 있는 노드에만 있다.
        uint32 event = None;
        // 변수 노드의 storages_의 번호나, 이벤트를 부르는 노드의 이벤트의 번호다.
        uint32 reference = None;
        // Any 핀의 원소 타입이다.
        nodegraph::PinTypeId element = nodegraph::UnresolvedPinType;
        bool isAnyArray = false;
        bool isAnySettled = false;
        bool isOpened = false;
        bool isReached = false;
        Visit visit = Visit::New;
        // 남는 실행 노드가 바로나 다른 값 노드를 거쳐 읽는 값 노드다. 디버그 노드를 뺄 때만 정한다.
        bool isLive = false;
        // 빼는 디버그 노드의 입력을 따라가다 마지막으로 들른 블록이다. 그 블록이 열려 있는 동안은
        // 이 노드가 읽는 남는 값이 모두 보인다.
        uint32 removedIn = None;
        // 마지막으로 만든 명령의 자리다. places_의 첫 핀이고, block이 열려 있는 동안 다시 쓴다.
        uint32 firstPlace = None;
        uint32 block = None;
    };

    struct Event {
        uint32 node = None;
        RigEvent event = RigEvent::Forward;
        Name name;
    };

    struct EventCall {
        uint32 caller = 0;
        uint32 callee = 0;
        uint32 node = 0;
    };

    // 함께 돌거나 함께 돌지 않는 명령의 묶음이다.
    struct Block {
        uint32 parent = None;
        // 이 블록을 고르는 명령의 자리다. 바깥 블록에 있다.
        uint32 start = 0;
        // 반복의 몸통이다. 여러 번 돈다.
        bool isLoopBody = false;
        bool isOpen = true;
    };

    // position 앞에 끼워 넣을 복사다.
    struct Insertion {
        uint32 position = 0;
        uint32 copy = 0;
        uint32 node = 0;
    };

    struct Pending {
        uint32 node = 0;
        uint32 next = 0;
    };

    using Step = Result<void> (ControlRigCompilation::*)() noexcept;

    // 차례로 부른다. 문서에 오류가 있으면 그 단계까지 하고 InvalidArgument다.
    Result<void> RunSteps(Span<const Step> steps) noexcept;

    // --- 문서(ControlRigCompilation.cpp) ---
    Result<void> CheckDocument() noexcept;
    Result<void> OpenDocument() noexcept;
    // 그래프의 노드를 nodes_에 더한다. call은 함수를 부르는 노드다.
    Result<void> AddScope(const ControlRigCompileGraph& graph, uint32 call = None) noexcept;
    Result<void> Write(Array<uint8>& out) noexcept;
    RigProgramTables Tables() const noexcept;

    // --- 노드와 연결(ControlRigCompileGather.cpp) ---
    Result<void> FindEvents() noexcept;
    Result<void> AddEvent(uint32 node) noexcept;
    Result<void> Gather() noexcept;
    Result<void> Reach(uint32 node) noexcept;
    Result<void> Open(uint32 node) noexcept;
    Result<void> CheckSettings(uint32 node) noexcept;
    // 접은 노드에 적은 값이 핀의 성분으로 온 것을 알린다. 성분에는 값을 적을 수 없다.
    Result<void> CheckComponentValues(uint32 node) noexcept;
    Result<void> ReportLostValue(uint32 node, Name pin) noexcept;
    Result<void> LinkInputs(uint32 node) noexcept;
    Result<void> LinkInput(uint32 node, const nodegraph::GraphEdge& edge) noexcept;
    Result<void> LinkOutputs(uint32 node) noexcept;
    // 문서의 핀 이름이 가리키는 것이다. 없으면 진단하고 비어 있다.
    Result<Optional<ControlRigPinPath>> FindPin(uint32 node, Name name, bool isOutput) noexcept;

    // --- 함수(ControlRigCompileFunctions.cpp) ---
    // 부르는 노드의 함수를 찾아 펼친다. 없거나 틀리면 진단하고 펼치지 않는다.
    Result<void> OpenCall(uint32 node) noexcept;
    Result<void> OpenFunction(uint32 node, const ControlRigCompileDocument& document,
                              const ControlRigCompileGraph& graph,
                              const ControlRigFunctionNodes& function) noexcept;
    Result<void> AddLocals(uint32 scope) noexcept;
    // 부르는 노드가 밖으로 이은 변수의 이름이다. 잇지 않았으면 비어 있다.
    Result<Optional<Name>> FindOuterVariable(uint32 call, Name inner) noexcept;
    Result<void> EmitCallFunction(uint32 node) noexcept;
    Result<void> EmitPureCall(uint32 node) noexcept;
    Result<void> EmitFunctionOutput(uint32 node) noexcept;
    // 부르는 노드의 입력을 읽어 Function Input의 자리로 삼고 지역 변수를 되돌린다.
    Result<void> BindInputs(uint32 node) noexcept;
    // Function Output의 핀에 맞는 부르는 노드의 핀이다.
    uint32 CallPinOf(uint32 output, uint32 pin) const noexcept;
    bool IsCallPinRead(uint32 output, uint32 pin) const noexcept;
    // 실행 핀이 있는 노드인지다. 함수의 노드 셋에만 쓴다.
    bool HasExecutionPin(uint32 node) const noexcept;
    // 부르는 노드나 Function Output의 핀에 함수가 정한 기본값이다.
    Result<void> ReadFunctionDefault(uint32 node, uint32 pin, ControlRigValue& out) noexcept;

    // --- 검사(ControlRigCompileChecks.cpp) ---
    Result<void> SettleAnyTypes() noexcept;
    Result<void> SettleAnyType(uint32 node) noexcept;
    // type은 first의 묶음이다.
    Result<void> ReportConflict(uint32 first, const ControlRigAnyType& type) noexcept;
    Result<void> CheckConnections() noexcept;
    // 에셋의 변수를 모두 프로그램의 표에 더한다.
    Result<void> CheckVariables() noexcept;
    Result<void> AddVariable(const ControlRigVariable& source) noexcept;
    // 모듈의 이름을 앞에 붙이는 글자가 들어 있는지다.
    Result<bool> HasSeparator(Name name) noexcept;
    Result<nodegraph::PinTypeId> CheckVariableType(const ControlRigVariable& source,
                                                   uint32 node) noexcept;
    // 변수의 타입과 처음 값이다. 틀리면 진단하고 initial이 비어 있다. node는 진단할 곳이다.
    Result<Storage> ReadVariable(const ControlRigVariable& source, uint32 node) noexcept;
    Result<void> CheckVariableNodes() noexcept;
    Result<void> CheckVariableNode(uint32 node) noexcept;
    // 변수 노드가 가리키는 storages_의 번호다. 없으면 진단하고 None이다. reportAt은 잘못을 알릴
    // 노드로 바뀐다.
    Result<uint32> FindStorage(uint32 node, uint32& reportAt) noexcept;
    Result<void> CheckCycles() noexcept;
    Result<void> WalkEvents() noexcept;
    Result<void> CheckEventCalls() noexcept;
    Result<void> AddEventCall(uint32 node) noexcept;
    Result<void> CheckEventDepths() noexcept;
    Result<void> WarnUnexecuted() noexcept;
    // 이벤트나 변수 노드의 name 속성이다. 빈 이름일 수 있다. 읽을 수 없으면 진단하고 비어 있다.
    Result<Optional<Name>> ReadNodeName(uint32 node) noexcept;

    // --- 상수(ControlRigCompileConstants.cpp) ---
    Result<RigOperand> PinConstant(uint32 node, uint32 pin) noexcept;
    Result<RigOperand> DefaultConstant(nodegraph::PinTypeId type) noexcept;
    // 문서의 핀에 적은 값이다. 적지 않았으면 핀의 기본값이다. 읽을 수 없으면 거짓이다.
    Result<bool> ReadPinValue(uint32 node, uint32 pin, ControlRigValue& out) noexcept;
    // 비어 있는 값을 기본값으로 채운다. 배열은 그대로 둔다.
    Result<void> FillDefault(nodegraph::PinTypeId type, const RigPinDefault& preset,
                             ControlRigValue& value) noexcept;
    // type의 값이고 열거자만 있는지다.
    Result<bool> IsValueOf(nodegraph::PinTypeId type, const ControlRigValue& value) noexcept;
    // value는 IsValueOf와 FillDefault를 지난 것이다. 비트가 같은 상수는 하나로 모은다.
    Result<RigOperand> AddConstant(nodegraph::PinTypeId type,
                                   const ControlRigValue& value) noexcept;
    Result<double> AddConstantName(Name name) noexcept;
    bool IsSameConstant(const RigProgramConstant& constant, nodegraph::PinTypeId type,
                        Span<const double> numbers) const noexcept;
    // 계층에 없는 요소를 알린다.
    Result<void> WarnUnknownElements(uint32 node, Name pin, nodegraph::PinTypeId type,
                                     const ControlRigValue& value) noexcept;

    // --- 디버그 노드 빼기(ControlRigCompileRemoval.cpp) ---
    // 프로그램에 넣지 않는 실행 노드인지다.
    bool IsRemoved(uint32 node) const noexcept;
    // 남는 노드가 쓰는 값 노드를 표시한다.
    Result<void> MarkLive() noexcept;
    Result<void> MarkLiveInputs(uint32 node) noexcept;
    // 빼는 노드가 여기서 처음 계산하게 했을 값 가운데 남는 노드도 쓰는 것을 만든다.
    Result<void> EnsureLiveInputs(uint32 node) noexcept;
    // 노드를 계산하기 전에 언제나 계산하는 입력이다. If와 Select는 고르는 핀뿐이다.
    Span<const Connection> UnconditionalInputs(uint32 node) const noexcept;

    // --- 값(ControlRigCompileValues.cpp) ---
    // 노드의 출력이 지금 블록에서 쓸 수 있게 값 노드의 명령을 만든다.
    Result<void> EnsureValue(uint32 node) noexcept;
    Result<void> EnsureInput(uint32 node, uint32 pin) noexcept;
    Result<void> EnsureInputs(uint32 node) noexcept;
    Result<void> EmitValue(uint32 node) noexcept;
    Result<void> EmitCall(uint32 node) noexcept;
    Result<void> EmitConstant(uint32 node) noexcept;
    Result<void> PlaceCallInputs(uint32 node) noexcept;
    Result<void> EmitIf(uint32 node) noexcept;
    Result<void> EmitSelect(uint32 node) noexcept;
    // 핀의 값을 새 블록 안에서 구해 target에 만든다.
    Result<void> EmitChoice(uint32 node, uint32 pin, uint32 start, RigOperand target) noexcept;
    // 핀의 값을 target에 만든다. 값 노드는 이미 만든 뒤다.
    Result<void> AssignInput(uint32 node, uint32 pin, RigOperand target) noexcept;
    // 핀의 값을 저장하는 자리에 넣는다. 핀이 같은 자리의 성분을 읽어도 된다.
    Result<void> AssignStorage(uint32 node, uint32 pin, RigOperand storage) noexcept;
    // 제자리에서 고칠 저장하는 자리다. 없으면 None이다.
    RigOperand InPlaceStorage(uint32 node, uint32 pin) const noexcept;
    // 읽을 자리다. 그대로 읽을 수 없으면 작업 값에 복사한다. 값 노드는 이미 만든 뒤다.
    Result<RigOperand> ReadInput(uint32 node, uint32 pin) noexcept;
    Result<RigOperand> ReadSource(uint32 node, const Connection& connection) noexcept;
    Result<RigOperand> ReadExecuted(uint32 node, const Connection& connection) noexcept;
    // 출력을 낸 블록이 돌지 않아도 기본값을 읽도록 한다.
    Result<void> ResetOutput(const Connection& connection, RigOperand place) noexcept;
    // position의 명령 앞에 place를 기본값으로 되돌리는 복사를 끼워 넣는다. node의 명령으로 적는다.
    Result<void> InsertReset(nodegraph::PinTypeId type, uint32 node, RigOperand place,
                             uint32 position) noexcept;
    Result<RigOperand> NewWork(nodegraph::PinTypeId type) noexcept;
    // 노드의 핀마다 하나씩 빈 자리를 지금 블록에 만든다.
    Result<void> AddPlaces(uint32 node) noexcept;
    RigOperand& PlaceOf(uint32 node, uint32 pin) noexcept {
        return places_[nodes_[node].firstPlace + pin];
    }
    Span<const Connection> InputsOf(uint32 node) const noexcept;
    Span<const Connection> InputsOf(uint32 node, uint32 pin) const noexcept;

    // --- 흐름(ControlRigCompileFlow.cpp) ---
    Result<void> EmitEvents() noexcept;
    Result<void> EmitEvent(uint32 event) noexcept;
    Result<void> EmitChain(uint32 node) noexcept;
    // 바깥 줄로 돌아올 실행 줄을 만든다.
    Result<void> EmitNested(uint32 node) noexcept;
    // node의 명령을 만들고 이어서 돌 노드로 바꾼다. 없으면 None이다.
    Result<void> EmitStep(uint32& node) noexcept;
    Result<void> EmitSequence(uint32& node) noexcept;
    Result<void> EmitBranch(uint32& node) noexcept;
    Result<void> EmitSwitch(uint32& node) noexcept;
    Result<void> EmitLoop(uint32& node) noexcept;
    Result<void> EmitLoopExit(uint32 node, RigOpcode opcode) noexcept;
    // target의 실행 줄을 새 블록 안에 만든다. start는 이 블록을 고르는 명령이다.
    Result<void> EmitBody(uint32 target, uint32 start) noexcept;
    Result<void> FinishEvent(uint32 event, uint32 firstJump) noexcept;
    Result<void> EnterNesting() noexcept;
    Result<void> OpenBlock(uint32 start, bool isLoopBody = false) noexcept;
    void CloseBlock() noexcept;
    Result<void> Emit(RigOpcode opcode, uint32 first = 0, uint32 second = 0,
                      uint32 third = 0) noexcept;
    Result<void> EmitCopy(const RigProgramCopy& copy) noexcept;
    // 명령이 읽는 피연산자를 표에 더하고 번호를 준다.
    Result<uint32> AddOperand(RigOperand operand) noexcept;
    // 갈래의 끝에서 나가는 Jump를 만든다. 목적지는 LandJumps가 채운다.
    Result<void> EmitJump(uint32& pending) noexcept;
    void LandJumps(uint32 pending) noexcept;
    uint32 Here() const noexcept {
        return static_cast<uint32>(code_.Size());
    }

    // --- 노드 묻기 ---
    const ControlRigCompileGraph& GraphOf(uint32 node) const noexcept {
        return *scopes_[nodes_[node].scope].graph;
    }
    // node와 같은 그래프에서 id인 노드다. 없으면 None이다.
    uint32 IndexOf(uint32 node, Guid id) const noexcept;
    // 변수 노드가 가리키는 자리다.
    RigOperand StorageOf(uint32 node) const noexcept {
        return storages_[nodes_[node].reference].place;
    }
    // rig의 변수나 지역 변수의 자리인지다. 읽은 뒤에 다른 노드가 고칠 수 있다.
    bool IsStorage(RigOperand operand) const noexcept {
        return operand.Table() == RigOperandTable::Variable ||
               (operand.Table() == RigOperandTable::Work && operand.Index() < localWorks_);
    }
    bool IsFlow(uint32 node, Kind kind) const noexcept;
    bool IsLoop(uint32 node) const noexcept;
    // 쓰일 때 계산하는 노드인지다. 변수를 읽는 노드는 명령이 없으므로 아니다.
    bool IsValueNode(uint32 node) const noexcept;
    // 실행 입력이 있는 노드인지다. 열지 않은 노드도 된다.
    Result<bool> IsExecuted(uint32 node) const noexcept;
    // 노드의 결과를 지금 블록에서 읽을 수 있는지다.
    bool IsVisible(uint32 node) const noexcept {
        return nodes_[node].block != None && blocks_[nodes_[node].block].isOpen;
    }
    bool HasAnyPin(uint32 node) const noexcept;
    Span<const ControlRigNodePin> PinsOf(uint32 node) const noexcept;
    uint32 FindPinIndex(uint32 node, StringView key) const noexcept;
    uint32 TargetOf(uint32 node, StringView key) const noexcept;
    // 첫 실행 출력이 가는 노드다.
    uint32 NextOf(uint32 node) const noexcept;
    // Any를 푼 핀 타입이다.
    nodegraph::PinTypeId TypeOf(uint32 node, uint32 pin) const noexcept;
    nodegraph::PinTypeId TypeOf(uint32 node, uint32 pin,
                                RigValueComponent component) const noexcept;
    StringView TypeName(nodegraph::PinTypeId type) const noexcept;
    // 컴파일하는 rig의 노드인지다. 아니면 다른 rig의 함수 안이다.
    bool IsOwnNode(uint32 node) const noexcept {
        return GraphOf(node).Document().Asset() == input_.asset;
    }
    // 문서의 자리다. pin은 그 노드의 핀으로 바꾼다.
    ControlRigSourceNode SourceOf(uint32 node, Name* pin = nullptr) const noexcept;
    // CheckFunction이 함수를 부르려고 만든 노드인지다. 문서에는 없다.
    bool IsProbe(uint32 node) const noexcept {
        return node != None && node == probe_;
    }
    bool IsChecking() const noexcept {
        return checked_.graph != nullptr;
    }

    // --- 진단 ---
    // 같은 노드의 같은 핀에 같은 코드는 한 번만 적는다. node가 None이면 문서의 진단이다. 다른 rig의
    // 노드면 오류만, 이 rig에 있는 부르는 노드에 적는다.
    Result<void> Report(Code code, uint32 node, Name pin, StringView message,
                        nodegraph::GraphDiagnosticSeverity severity =
                            nodegraph::GraphDiagnosticSeverity::Error) noexcept;

    template <typename... Args>
    Result<void> ReportFormat(Code code, uint32 node, Name pin, StringView format,
                              const Args&... args) noexcept {
        StringBuilder<> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return Report(code, node, pin, message.View());
    }

    // 검사하는 중이면 언제나 경고다.
    Result<void> AddDiagnostic(Code code, nodegraph::GraphDiagnosticSeverity severity, Guid graph,
                               Guid node, Name pin, StringView message) noexcept;
    // 부르는 함수의 접힌 그래프를 펼치지 못했다. 부르는 노드에 적고, 이 문서의 함수면 문제의
    // 노드에도 적는다.
    Result<void> ReportFunctionProblems(uint32 node, const ControlRigCompileDocument& document,
                                        Span<const nodegraph::FlattenProblem> problems) noexcept;
    // 펼치지 못한 접힌 그래프의 문제를 노드마다 한 번 적는다.
    Result<void> ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems,
                                       nodegraph::GraphDiagnosticSeverity severity) noexcept;
    // 진단을 적고 컴파일을 끝낸다.
    Result<void> Stop(Code code, uint32 node, StringView message) noexcept;

    const ControlRigCompileInput& input_;
    Allocator& allocator_;
    nodegraph::GraphDiagnosticList& diagnostics_;
    NamePool& names_;
    bool hasErrors_ = false;

    ControlRigCompileLibrary& library_;
    Reported& reported_;
    // CheckFunction이 보는 함수와 그것을 부르는 노드다.
    ControlRigFunctionNodes checked_;
    uint32 probe_ = None;
    Array<Scope> scopes_;
    const Optional<ControlRigPendingEdge> nothingPending_{};

    // scope마다 그래프의 노드 순서다.
    Array<Node> nodes_;
    // 닿은 노드가 닿은 차례로 있다.
    Array<uint32> reached_;
    Array<Connection> connections_;
    Array<PinUse> uses_;
    Array<nodegraph::PinRef> ends_;
    Array<Event> events_;
    Array<EventCall> calls_;
    HashMap<Name, uint32> namedEvents_;
    HashMap<Name, uint32> variableIndices_;
    Array<Storage> storages_;

    // --- 프로그램의 표 ---
    Array<RigInstruction> instructions_;
    Array<uint32> instructionNodes_;
    Array<RigOperand> operands_;
    Array<RigProgramConstant> constants_;
    // 내용의 해시로 찾는다. 해시가 같은 상수는 nextConstant_로 이어진다.
    HashMap<uint64, uint32> constantIndices_;
    Array<uint32> nextConstants_;
    Array<double> pendingNumbers_;
    Array<double> numbers_;
    Array<Name> constantNames_;
    HashMap<Name, uint32> nameIndices_;
    // 앞의 localWorks_개는 지역 변수다.
    Array<RigProgramWork> works_;
    uint32 localWorks_ = 0;
    Array<RigProgramVariable> variables_;
    // 변수들의 처음 값이 쓰는 수의 합이다.
    uint64 variableNumbers_ = 0;
    Array<RigProgramNode> programNodes_;
    Array<uint32> programNodeSources_;
    Array<RigProgramCopy> copies_;
    Array<RigProgramJump> jumps_;
    Array<RigProgramLoop> loops_;
    Array<RigProgramEvent> programEvents_;

    // --- 지금 만드는 이벤트 ---
    // 명령의 번호는 이벤트의 처음부터 센다. FinishEvent가 표로 옮긴다.
    Array<RigInstruction> code_;
    Array<uint32> codeNodes_;
    Array<Insertion> insertions_;
    // 넣은 복사의 (자리, 위치)다.
    HashMap<uint64, uint32> insertionKeys_;
    Array<Block> blocks_;
    Array<RigOperand> places_;
    Array<Pending> pending_;
    uint32 event_ = 0;
    uint32 block_ = None;
    uint32 loopDepth_ = 0;
    // 지금 함수를 부른 자리의 깊이다. Break와 Continue는 이보다 안쪽의 반복에만 듣는다.
    uint32 loopBase_ = 0;
    uint32 nesting_ = 0;
    // 지금 명령을 만드는 노드다.
    uint32 current_ = 0;
};

// 문서가 틀려서 나는 오류인지다. 나머지는 할당처럼 문서와 상관없는 것이다.
constexpr bool IsControlRigDocumentError(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument || error == ErrorCode::CorruptData ||
           error == ErrorCode::TypeMismatch || error == ErrorCode::NotFound ||
           error == ErrorCode::Unsupported || error == ErrorCode::CapacityExceeded ||
           error == ErrorCode::Overflow;
}

} // namespace rocks
