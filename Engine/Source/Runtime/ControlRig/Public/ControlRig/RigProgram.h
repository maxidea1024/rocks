#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RegisteredRigNode.h>
#include <ControlRig/RigArray.h>
#include <ControlRig/RigEvent.h>
#include <ControlRig/RigInstruction.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgramTables.h>
#include <ControlRig/RigValueType.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class RigProgramLinker;

// 검사를 지나 실행할 수 있는 rig 프로그램이다(Docs/Design/ControlRig 3.7·7.3절). 바뀌지 않으므로
// 같은 rig를 쓰는 캐릭터들이 함께 쓰고, 여러 스레드가 함께 돌려도 된다. 캐릭터마다의 상태는
// RigProgramRunner에 있다. Link 뒤에 옮기지 않는다.
//
// 사용 예:
//   RigProgram program(allocator);
//   if (auto linked = program.Link(tables, EngineRigNodes(), names); !linked) { return linked; }
//   RigProgramRunner runner(allocator);
//   if (auto created = runner.Create(program, hierarchy); !created) { return created; }
class ROCKS_CONTROLRIG_API RigProgram {
public:
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    // 연결한 변수다.
    struct Variable {
        Name name;
        RigValueType type = RigValueType::Float;
        bool isArray = false;
        bool isPublic = false;
        // 배열이면 배열의 번호이고, 아니면 인스턴스 블록의 자리(byte)다.
        uint32 location = 0;
    };

    struct Event {
        RigEvent event = RigEvent::Forward;
        Name name;
        uint32 firstInstruction = 0;
        uint32 endInstruction = 0;
    };

    explicit RigProgram(Allocator& allocator) noexcept;

    RigProgram(const RigProgram&) = delete;
    RigProgram& operator=(const RigProgram&) = delete;

    // tables를 검사하고 실행할 모양으로 바꾼다. 한 번만 부른다. tables는 이 호출 동안만 있으면
    // 된다. 등록표의 노드는 복사하고 lease를 쥔다. 게임 스레드에서 부른다. names는
    // 프로그램보다 오래 살아야 한다.
    //
    // 오류: 표가 규칙에 맞지 않음(7.3절) CorruptData, 등록되지 않은 노드 DependencyFailed, 버전이
    // 다른 노드 Unsupported, 할당 실패. 실패한 프로그램은 버린다.
    Result<void> Link(const RigProgramTables& tables, const RigNodeRegistry& registry,
                      NamePool& names) noexcept;

    bool IsLinked() const noexcept {
        return isLinked_;
    }

    Span<const Event> Events() const noexcept {
        return events_.View();
    }

    // 이벤트의 번호다. 없으면 NoIndex다. name은 Named에만 쓴다.
    uint32 FindEvent(RigEvent event, Name name = Name()) const noexcept;

    Span<const Variable> Variables() const noexcept {
        return variables_.View();
    }

    // 변수의 번호다. 없으면 NoIndex다.
    uint32 FindVariable(Name name) const noexcept;

    // 연결할 때 받은 이름 풀이다. 연결한 프로그램에만 쓴다.
    NamePool& Names() const noexcept {
        return *names_;
    }

    // 노드의 수다. RigNodeFailure::node는 이보다 작다. 번호는 RigProgramTables::nodes와 같다.
    uint32 NodeCount() const noexcept {
        return static_cast<uint32>(nodes_.Size());
    }

    // 입력, 변수, 컨트롤이 그대로여도 Forward의 결과가 달라질 수 있는지다. 이런 rig는 매 프레임
    // 푼다: 시간을 읽거나 상태를 갖는 노드(RigStateUse::Cache는 빼고)가 있거나, 변수에 쓴다.
    // Forward가 부르는 이벤트도 본다. 컨트롤, 피벗, 메타데이터에 프레임마다 쌓는 것은 알지 못한다.
    bool ChangesWithoutInput() const noexcept {
        return changesWithoutInput_;
    }

    // 노드 종류의 키다. 등록한 모듈의 글자다.
    StringView NodeKey(uint32 node) const noexcept {
        return nodes_[node].registered.type.key;
    }

private:
    friend class RigProgramLinker;
    friend class RigProgramRunner;
    friend class RigNodeContext;

    struct alignas(MaxRigValueAlignment) Block {
        uint8 bytes[MaxRigValueAlignment];
    };

    // 연결한 피연산자가 있는 곳이다.
    enum class Home : uint8 {
        // constants_. 모든 인스턴스가 함께 쓴다.
        Constants,
        // 인스턴스의 블록이다. 작업, 변수, Element 상수의 사본이 있다.
        Instance,
        ConstantArrays,
        InstanceArrays
    };

    struct Location {
        // 배열이면 배열의 번호이고, 아니면 자리(byte)다.
        uint32 offset = 0;
        Home home = Home::Constants;
        RigValueType type = RigValueType::Float;
    };

    // 노드에 넘길 값이다. 인스턴스를 만들 때 포인터로 바꿔 둔다.
    struct Output {
        Location location;
        // 부르기 전에 기본값으로 채우는지다. InOut은 채우지 않는다.
        bool isReset = true;
    };

    struct Node {
        RegisteredRigNode registered;
        const void* settings = nullptr;
        uint32 firstInput = 0;
        uint32 inputCount = 0;
        uint32 firstOutput = 0;
        uint32 outputCount = 0;
        // 상태가 있으면 그 번호다.
        uint32 state = NoIndex;
    };

    enum class CopyMode : uint8 {
        Bytes,
        Array,
        BoolToInt,
        BoolToFloat,
        IntToFloat,
        QuaternionToRotator,
        RotatorToQuaternion,
        // 색의 성분은 메모리에 float로 있다.
        SingleToDouble,
        DoubleToSingle,
        IntToSingle,
        BoolToSingle
    };

    struct Copy {
        Location source;
        Location target;
        CopyMode mode = CopyMode::Bytes;
        uint32 size = 0;
    };

    struct Loop {
        Location source;
        Location index;
        Location ratio;
        Location element;
        bool isArray = false;
        bool hasIndex = false;
        bool hasRatio = false;
        bool hasElement = false;
        // 상태를 갖는 노드가 안에 있어 차례 번호가 필요하다.
        bool needsSlice = false;
        // 디버그 노드가 안에 있어, 그릴 곳이 있을 때만 차례 번호가 필요하다.
        bool needsDebugSlice = false;
        // 반복 안의 반복이라 (바깥 차례, 이 차례)의 표가 필요하다.
        bool isNested = false;
    };

    struct State {
        uint32 size = 0;
        RigStateUse use = RigStateUse::Continuous;
    };

    struct ArrayStart {
        RigValueType type = RigValueType::Float;
        // 처음 내용인 상수 배열이다. 없으면 빈 배열이다.
        uint32 constant = NoIndex;
    };

    Array<RigInstruction> instructions_;
    Array<Block> constants_;
    Array<RigArray> constantArrays_;
    // 새 인스턴스의 블록의 내용이다.
    Array<Block> instanceImage_;
    Array<ArrayStart> instanceArrays_;
    Array<Location> inputs_;
    Array<Output> outputs_;
    // JumpIfFalse와 JumpTable이 읽는 값이다. 명령의 피연산자가 이 표의 번호로 바뀐다.
    Array<Location> conditions_;
    Array<Copy> copies_;
    Array<RigProgramJump> jumps_;
    Array<Loop> loops_;
    Array<State> states_;
    Array<Node> nodes_;
    Array<Variable> variables_;
    Array<Event> events_;
    FrameArena settings_;
    // 표의 이름이 든 풀이다. 노드가 이름의 글자를 읽고 새 이름을 만들 때 쓴다.
    NamePool* names_ = nullptr;
    bool isLinked_ = false;
    bool changesWithoutInput_ = false;
};

} // namespace rocks
