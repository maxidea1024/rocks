#pragma once

#include <AnimationGraph/AnimationNodePin.h>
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

// 문서 하나의 컴파일이다(Docs/Design/AnimationGraph 13.7절). 한 번 쓰고 버린다.
//
// Report는 진단을 더하고 성공을 돌려준다. Run이 단계가 끝날 때마다 오류 진단이 있는지 보고 멈춘다.
// 단계의 함수가 실패를 돌려주는 것은 할당 실패처럼 문서와 상관없는 오류뿐이다.
class AnimationGraphCompilation {
public:
    AnimationGraphCompilation(const AnimationGraphCompileInput& input, Allocator& allocator,
                              nodegraph::GraphDiagnosticList& diagnostics) noexcept;

    Result<void> Run(Array<uint8>& out) noexcept;

private:
    using Code = AnimationGraphDiagnosticCode;

    static constexpr uint32 None = NumericLimits<uint32>::Max();

    enum class Visit : uint8 {
        New,
        Open,
        Done
    };

    struct Pin {
        AnimationNodePin type;
        Name name;
    };

    // 입력 핀 하나와 거기에 들어오는 것이다.
    struct Input {
        // 노드의 핀 가운데 몇째인지다. 읽기 노드가 저장 노드를 가리키는 숨은 입력이면 None이다.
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

    // 문서의 노드 하나다.
    struct Node {
        const nodegraph::GraphNode* graph = nullptr;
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
        // 깊이 우선으로 도는 단계마다 New에서 시작한다.
        Visit visit = Visit::New;
        // 가리키는 클립이나 블렌드다(input_.assets의 번호). 자세가 에셋을 따르는 노드만 갖는다.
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
        // 재경유 노드에서 사슬의 끝이다(rerouteEnds_의 번호). 아직 찾지 않았으면 None이다.
        uint32 rerouteEnd = None;
        // 값 노드의 첫 결과 자리다.
        uint32 firstResult = 0;
        // 마지막으로 이 명령을 필요 목록에 넣은 자세 노드다.
        uint32 requiredBy = None;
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
    Result<void> IndexGraph() noexcept;
    Result<void> FindRoots() noexcept;
    Result<void> AddSavedPose(uint32 index) noexcept;
    Result<void> Write(Array<uint8>& out) noexcept;

    // --- 닿은 노드 모으기 (AnimationGraphCompileGather.cpp) ---
    Result<void> Gather() noexcept;
    // 종류, 버전, 속성, 핀을 확인한다. 틀렸으면 진단하고 type을 비워 둔다. 두 번째부터는 아무것도
    // 하지 않는다.
    Result<void> Open(uint32 index) noexcept;
    Result<void> OpenInputs(uint32 index) noexcept;
    Result<void> OpenSavedPoseInput(uint32 index) noexcept;
    Result<void> FollowEdge(const nodegraph::GraphEdge& edge, Input& out) noexcept;
    Result<uint32> FindRerouteEnd(uint32 index) noexcept;
    Result<void> CheckCycles() noexcept;
    Result<void> ReportCycle(uint32 index) noexcept;

    // --- 노드 확인 (AnimationGraphCompileNodes.cpp) ---
    Result<void> CheckNodes() noexcept;
    Result<void> CheckInput(uint32 index, Input& input) noexcept;
    Result<void> CheckSource(uint32 index, Input& input) noexcept;
    Result<void> CheckInputValue(uint32 index, Input& input) noexcept;
    Result<void> CheckParameter(uint32 index) noexcept;
    Result<void> CheckConstant(uint32 index) noexcept;
    Result<void> CheckReferences(uint32 index, bool& resolved) noexcept;
    // 이름을 읽을 수 없거나 비었으면 진단하고 named를 거짓으로 한다.
    Result<void> CheckSlot(uint32 index, bool& named) noexcept;
    Result<void> CheckSettings(uint32 index) noexcept;
    Result<void> CheckPoseUses() noexcept;
    Result<void> CheckPoseSpaces() noexcept;
    Result<uint32> AddValue(AnimationValueType type, const AnimationGraphValue& value) noexcept;
    // 프로그램에 적을 수 없을 만큼 긴 이름인지다.
    Result<bool> IsNameTooLong(Name name) const noexcept;

    // --- 표 만들기 (AnimationGraphCompileTables.cpp) ---
    Result<void> OrderPoses() noexcept;
    Result<void> BuildCommands() noexcept;
    Result<void> BuildPoses() noexcept;
    Result<void> AppendCommands(uint32 root) noexcept;
    Result<void> AppendCommand(uint32 index) noexcept;
    Result<void> AppendRequired(uint32 pose, uint32 root) noexcept;
    Result<void> AppendInputs(uint32 index, AnimationProgramRange& out) noexcept;
    Result<void> AppendProperties(uint32 index, AnimationProgramRange& out) noexcept;
    Result<uint32> AppendNodeType(const AnimationNodeType& type) noexcept;
    Result<AnimationValueRef> AppendConstant(uint32 value) noexcept;
    Result<AnimationValueRef> ValueOf(const Input& input) noexcept;
    Result<void> ReportTooLarge() noexcept;

    // --- 도우미 ---
    uint32 IndexOf(Guid id) const noexcept;
    bool IsReroute(const Node& node) const noexcept;
    bool IsValueInput(uint32 index, const Input& input) const noexcept;
    bool IsPoseInput(uint32 index, const Input& input) const noexcept;
    void ResetVisits() noexcept;

    Span<Input> InputsOf(uint32 index) noexcept {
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

    template <typename... Args>
    Result<void> ReportFormat(Code code, uint32 node, Name pin, StringView format,
                              const Args&... args) noexcept {
        StringBuilder<> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        return Report(code, node, pin, message.View());
    }

    // 읽기에 실패했을 때 쓴다. 문서와 상관없는 오류는 그대로 돌려주고 나머지는 진단으로 바꾼다.
    Result<void> ReportUnless(ErrorCode error, Code code, uint32 node, Name pin,
                              StringView message) noexcept {
        return IsAnimationSystemError(error) ? Result<void>::Failure(error)
                                             : Report(code, node, pin, message);
    }

    const AnimationGraphCompileInput& input_;
    Allocator& allocator_;
    nodegraph::GraphDiagnosticList& diagnostics_;
    NamePool& names_;
    bool hasErrors_ = false;

    // 접힌 그래프를 편 사본과, 옮긴 노드의 원래 그래프(노드 id 순)다.
    nodegraph::Graph flat_;
    Array<nodegraph::FlattenedNodeOwner> owners_;
    // 컴파일하는 그래프다. 문서의 주 그래프이거나 flat_이다.
    const nodegraph::Graph* graph_ = nullptr;

    // graph_의 노드와 순서가 같다.
    Array<Node> nodes_;
    // nodes_의 번호를 노드 id 순으로 놓은 것이다.
    Array<uint32> byId_;
    // 간선을 받는 노드끼리 모은 것이다.
    Array<const nodegraph::GraphEdge*> incoming_;
    Array<Pin> pins_;
    Array<Input> inputs_;
    Array<RerouteEnd> rerouteEnds_;
    Array<Value> values_;
    HashMap<Name, uint32> parameters_;
    HashMap<Name, uint32> savedPoses_;
    HashMap<Name, uint32> slots_;
    Array<AnimationReference> references_;
    uint32 output_ = None;
    // 결과가 쓰는 노드다. 닿은 순서다.
    Array<uint32> reached_;
    // 자세 노드다. 받는 쪽이 앞이다.
    Array<uint32> poseOrder_;
    Array<Frame> stack_;

    AnimationProgramTables tables_;
    Array<const AnimationNodeType*> nodeTypes_;
    HashMap<ConstantKey, uint32, ConstantKeyHash> constants_;
    uint32 resultCount_ = 0;
};

} // namespace rocks
