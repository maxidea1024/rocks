#pragma once

#include <Base/Types.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNameBudget.h>
#include <ControlRig/RigNodeFailure.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigValueSlot.h>
#include <ControlRig/RigValueView.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class RigExecutionContext;

// rig 프로그램 하나를 계층 하나에 대고 도는 실행기다(Docs/Design/ControlRig 7.4·7.5절). 작업 값,
// 변수, 노드의 상태를 갖는다. 캐릭터마다 하나씩 만든다.
//
// 만들 때 메모리를 모두 잡는다. 그 뒤로는 배열이 전보다 커지거나 반복이 전보다 많이 돌 때만
// 할당한다. 한 번에 한 스레드만 쓴다. program과 hierarchy는 실행기보다 오래 살고 옮기지 않아야
// 한다.
//
// 사용 예:
//   RigProgramRunner runner(allocator);
//   if (auto created = runner.Create(program, hierarchy); !created) { return created; }
//   const uint32 forward = program.FindEvent(RigEvent::Forward);
//   if (forward != RigProgram::NoIndex) {
//       RigExecuteInput input;
//       input.deltaSeconds = deltaSeconds;
//       const RigExecuteResult result = runner.Execute(forward, input);
//   }
class ROCKS_CONTROLRIG_API RigProgramRunner {
private:
    using Block = RigProgram::Block;

public:
    // 실행기가 도는 동안 쓰는 임시 메모리와, 계층에 딸린 기억이다. 한 계층을 차례로 도는 실행기들이
    // 하나를 함께 쓴다(18.2절). 모듈이 많은 rig가 요소의 글자를 모듈마다 쥐지 않게 한다.
    class Memory {
    public:
        explicit Memory(Allocator& allocator) noexcept
            : scratch_(allocator), elementTexts_(allocator) {
        }

        Memory(const Memory&) = delete;
        Memory& operator=(const Memory&) = delete;

    private:
        friend class RigProgramRunner;
        friend class RigNodeContext;

        Array<Block> scratch_;
        // 요소의 번호마다 이름의 글자다(RigNodeContext::ElementText).
        Array<NameLease> elementTexts_;
        uint32 newNameCount_ = 0;
    };

    // 다른 실행기에서 받아 올 변수다.
    struct VariableSource {
        RigProgramRunner& runner;
        uint32 variable = 0;
        // runner가 도는 모듈과 그 커넥터다. 요소의 짧은 이름을 여기에서 푼다.
        uint32 module = RigHierarchy::NoModule;
        const RigConnections* connections = nullptr;
    };

    // Failures()가 갖는 기록의 수의 상한이다.
    static constexpr uint32 MaxFailures = 64;
    // 반복 안의 노드 하나가 가질 수 있는 상태의 수다. 넘는 차례에서는 그 노드가 LimitExceeded로
    // 실패한다.
    static constexpr uint32 MaxStatesPerNode = 65536;

    // RigNodeContext::History가 갖는 메모리의 상한이다. 노드 하나의 모든 차례를 더한 것과, 실행기
    // 하나의 모든 노드를 더한 것이다. 다른 실행기로 옮길 때(CopyFrom) 옮기는 양이기도 하다.
    static constexpr usize MaxNodeHistoryBytes = 16 * 1024 * 1024;
    static constexpr usize MaxHistoryBytes = 64 * 1024 * 1024;

    // 만들기가 아닌 이벤트에서 노드가 새로 만들 수 있는 이름의 수다(10.7절). 만들기를 실행하면 다시
    // 센다. 넘으면 이름을 만드는 노드가 LimitExceeded로 실패한다.
    static constexpr uint32 MaxNewNames = 1024;

    explicit RigProgramRunner(Allocator& allocator) noexcept;

    RigProgramRunner(const RigProgramRunner&) = delete;
    RigProgramRunner& operator=(const RigProgramRunner&) = delete;

    // program을 hierarchy에 대고 돌 준비를 한다. 전에 만든 것은 버린다. 변수는 기본값이고 상태는
    // 없다. program은 연결된 것이어야 한다. nameBudget은 노드가 만드는 이름을 세는 곳이다. 엔진의
    // 것을 그대로 쓰고, 시험만 따로 준다. 같은 계층을 도는 실행기가 여럿이면 memory 하나를 함께
    // 준다. 실행기보다 오래 살아야 한다. 비우면 자기 것을 쓴다.
    //
    // 오류: 할당 실패. 그때 실행기는 비어 있다.
    Result<void> Create(const RigProgram& program, RigHierarchy& hierarchy,
                        RigNameBudget& nameBudget = EngineRigNameBudget(),
                        Memory* memory = nullptr) noexcept;

    // 이벤트 하나를 끝까지 돈다. event는 RigProgram::FindEvent의 번호다.
    //
    // 노드가 실패해도 멈추지 않는다. 그 노드의 결과는 노드가 쓴 값이고, 쓰지 않았으면
    // 기본값이다(7.6절). 노드의 함수 안에서 부르지 않는다.
    RigExecuteResult Execute(uint32 event, const RigExecuteInput& input) noexcept;

    // 변수의 자리다. variable은 RigProgram::FindVariable의 번호다. 읽고 쓴다. 다음 Create까지
    // 유효하다.
    //
    // 사용 예:
    //   runner.Variable(speed).Get<double>() = 120.0;
    RigValueSlot Variable(uint32 variable) noexcept;

    // source의 값을 변수 variable로 옮긴다(18.7절). 타입이 다르면 핀을 이을 때처럼 바꾼다. 배열은
    // 타입이 같아야 한다. 요소의 키는 source의 모듈에서 풀어 전체 이름으로 옮긴다. 두 실행기의
    // 계층은 같아야 한다.
    //
    // 옮긴 만큼 명령으로 센다. 바꿀 수 없는 값이나 할당 실패는 노드가 없는 오류로 적고 앞의 값을
    // 둔다. input에서는 maxInstructions와 module만 본다.
    RigExecuteResult ReceiveVariable(uint32 variable, const VariableSource& source,
                                     const RigExecuteInput& input) noexcept;

    // 변수를 모두 기본값으로 되돌린다. 오류: 배열의 할당 실패. 그때 앞의 변수만 되돌아갔을 수 있다.
    Result<void> ResetVariables() noexcept;

    // 노드의 상태를 모두 버린다. 다음 실행에서 모든 노드의 IsFirstRun이 참이다. 순간 이동처럼 앞
    // 프레임과 이어지지 않을 때 부른다.
    void ResetState() noexcept;

    // Continuous인 상태만 다음 실행에서 처음부터 시작하게 한다. 난수처럼 이어지는 상태는 그대로다.
    // 한동안 쉬었다가 다시 돌 때 부른다.
    void InterruptState() noexcept;

    // 같은 program으로 만든 source의 변수, 상태, 오류의 기록을 옮긴다. 다음 실행의 결과가 source와
    // 같다. 계층은 옮기지 않는다: 부르는 쪽이 이 실행기의 계층도 source의 것과 같게 한다. 자리가
    // 남아 있으면 할당하지 않는다. 오류: OutOfMemory. 그때는 다시 옮길 때까지 실행하지 않는다.
    Result<void> CopyFrom(const RigProgramRunner& source) noexcept;

    // 만든 뒤로, 또는 ClearFailures 뒤로 난 오류다. 같은 노드의 같은 오류는 한 번만 있다.
    // MaxFailures개까지이고 난 순서다.
    Span<const RigNodeFailure> Failures() const noexcept {
        return failures_.View();
    }

    void ClearFailures() noexcept;

private:
    friend class RigNodeContext;

    using CopyMode = RigProgram::CopyMode;

    struct Copy {
        const void* source = nullptr;
        void* target = nullptr;
        CopyMode mode = CopyMode::Bytes;
        uint32 size = 0;
    };

    struct Loop {
        // 배열이면 array만, 아니면 count만 있다.
        const RigArray* array = nullptr;
        const int32* count = nullptr;
        int32* index = nullptr;
        double* ratio = nullptr;
        void* element = nullptr;
        uint32 elementSize = 0;
        bool needsSlice = false;
        bool needsDebugSlice = false;
        // 겹친 반복의 차례 번호 표다. 없으면 NoIndex다.
        uint32 slices = RigProgram::NoIndex;
    };

    // 차례 하나의 기억이다(RigNodeContext::History).
    struct StateHistory {
        explicit StateHistory(Allocator& allocator) noexcept : memory(allocator) {
        }

        // 가장 길었을 때의 크기다. 짧아져도 줄이지 않는다.
        Array<Block> memory;
        uint64 owner = 0;
        // 쓰는 바이트의 수다. 0이면 이어지는 것이 없다.
        usize bytes = 0;
    };

    // 노드 하나의 상태들이다. 차례 번호로 고른다.
    struct NodeState {
        explicit NodeState(Allocator& allocator) noexcept
            : memory(allocator), lastRuns(allocator), histories(allocator) {
        }

        Array<Block> memory;
        // 차례마다 마지막으로 실행한 회차다. 0이면 실행한 적이 없다.
        Array<uint64> lastRuns;
        // 기억을 쓴 차례까지만 있다.
        Array<StateHistory> histories;
        // histories의 메모리를 더한 것이다.
        usize historyBlocks = 0;
        uint32 blockCount = 0;
        RigStateUse use = RigStateUse::Continuous;
    };

    // 도는 중인 반복이다.
    struct Frame {
        const Loop* loop = nullptr;
        uint32 begin = 0;
        uint32 end = 0;
        uint32 iteration = 0;
        uint32 count = 0;
        uint32 slice = 0;
        // 바깥부터의 차례를 섞은 수다(RigNodeContext::IterationKey).
        uint64 key = 0;
    };

    // Execute 한 번의 진행이다.
    struct Run {
        RigExecutionContext& context;
        RigExecuteResult result;
    };

    using SliceMap = HashMap<uint64, uint32>;

    void Clear() noexcept;
    Result<void> Build(const RigProgram& program) noexcept;
    Result<void> BuildValues(const RigProgram& program) noexcept;
    Result<void> BuildFlow(const RigProgram& program) noexcept;
    Result<void> BuildStates(const RigProgram& program) noexcept;
    const void* Address(const RigProgram::Location& location) const noexcept;
    void* MutableAddress(const RigProgram::Location& location) noexcept;
    const RigArray& ArrayAt(const RigProgram::Location& location) const noexcept;
    static bool IsArrayHome(RigProgram::Home home) noexcept;

    bool RunEvent(uint32 index, Run& run) noexcept;
    // 반복의 다음 차례를 준비한다. 거짓이면 명령의 한도를 넘었다.
    bool StartIteration(Frame& frame, const Frame* outer, Run& run) noexcept;
    uint32 NestedSlice(SliceMap& slices, uint32 outer, uint32 iteration) noexcept;
    // 거짓이면 명령의 한도를 넘었다.
    // frame은 노드를 안에 둔 반복이다. 없으면 nullptr이다.
    bool CallNode(uint32 index, const Frame* frame, uint64 eventRun, Run& run) noexcept;
    // 거짓이면 상태를 얻지 못해 노드를 부르지 않는다. 오류를 알렸다.
    bool SelectState(uint32 index, uint32 slice, uint64 eventRun,
                     RigExecutionContext& context) noexcept;
    // state의 차례 slice가 갖는 기억이다. 앞과 이어지지 않으면 0으로 채우고 isNew가 참이다. 오류:
    // OutOfMemory, CapacityExceeded. 그때 isNew는 참이고 다음에 처음부터 시작한다.
    Result<void*> HistoryMemory(uint32 state, uint32 slice, usize bytes, uint64 owner,
                                bool& isNew) noexcept;
    Result<void> GrowHistory(NodeState& state, StateHistory& history, usize blockCount) noexcept;
    Result<void> CopyHistories(NodeState& state, const NodeState& source) noexcept;
    // 거짓이면 명령의 한도를 넘었다.
    bool RunCopy(const Copy& copy, Run& run) noexcept;
    uint32 FindJump(const RigInstruction& instruction, uint32 next) const noexcept;
    // elements는 오류마다의 요소다. 비어 있으면 요소가 없는 오류다.
    void Record(uint32 node, uint32 errors, RigExecuteResult& result,
                Span<const RigElementKey> elements = Span<const RigElementKey>()) noexcept;
    // 실행하는 노드 하나가 쓰는 메모리다. 할당하지 못하면 nullptr이다.
    void* ScratchMemory(usize bytes) noexcept;

    Allocator& allocator_;
    const RigProgram* program_ = nullptr;
    RigHierarchy* hierarchy_ = nullptr;
    // 작업, 변수, Element 상수의 사본이다.
    Array<Block> values_;
    Array<RigArray> arrays_;
    // 프로그램의 표를 이 인스턴스의 주소로 바꾼 것이다. 순서와 번호는 프로그램과 같다.
    Array<RigValueView> inputs_;
    Array<RigValueSlot> outputs_;
    Array<const void*> conditions_;
    Array<Copy> copies_;
    Array<Loop> loops_;
    Array<SliceMap> slices_;
    Array<NodeState> states_;
    // 모든 노드의 historyBlocks를 더한 것이다.
    usize historyBlocks_ = 0;
    // 이벤트마다 실행한 회차다.
    Array<uint64> eventRuns_;
    Array<RigNodeFailure> failures_;
    // 노드마다 failures_에 적은 오류의 bit이다. 마지막은 노드가 없는 오류의 것이다.
    Array<uint16> recordedErrors_;
    // 함께 쓸 것을 받지 않았을 때 쓴다.
    Memory ownMemory_;
    Memory* memory_ = &ownMemory_;
    RigNameBudget* nameBudget_ = nullptr;
    // 지금 도는 모듈이다. 오류에 적는다.
    uint32 module_ = RigHierarchy::NoModule;
};

} // namespace rocks
