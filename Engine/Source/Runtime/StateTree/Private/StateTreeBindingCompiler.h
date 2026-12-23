#pragma once

#include "StateTreeCompilerInternal.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Object/ValueLocation.h>
#include <PropertyBinding/PropertyCopyRules.h>
#include <StateTree/StateTreeBindingSegment.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreePropertyRefType.h>

namespace rocks {

struct StateTreeDelegateDispatcher;
struct StateTreePropertyRef;

// StateTree 컴파일 8a단계, property binding이다(UE StateTreePropertyBindingCompiler·
// GetAndValidateBindings — Docs/Design/StateTree 7.4–7.7절). StateTreeCompiler::Compile이 id 검사
// 뒤 스택에 하나 만들어 Compile을 한 번 부른다. 컴파일러·template·실행 노드의 friend다.
//
// 대상 순(노드 번호 → 상태 매개변수)으로 binding을 풀고(소스 접근 규칙·경로·호환·출력 판정),
// 용도 검사(Input 필수·Context 자동 binding)를 한 뒤 입력·출력 복사 묶음을 template에 붙인다.
// 대상이 property ref인 binding은 복사가 아니라 참조 표에 넣는다(8.7절 —
// StateTreeBindingReferences.cpp). 대상이 delegate listener인 binding과 전환의 binding은 dispatcher
// 번호를 준다(9.12절 — StateTreeBindingDelegates.cpp).
//
// 오류 규칙은 컴파일러와 같다: 데이터 오류는 로그하고 Fail로 첫 코드를 기억한 뒤 이어 가고(Compile
// 끝이 실패로 바꾼다), 할당 실패만 Failure로 돌려준다.
class StateTreeBindingCompiler {
public:
    explicit StateTreeBindingCompiler(StateTreeCompiler& compiler) noexcept;

    Result<void> Compile() noexcept;

    using TypeMatch = bool (*)(const ValueType& type) noexcept;
    // schema가 matches인 struct를 담는지다(안쪽 struct와 컨테이너의 값까지).
    static Result<bool> HoldsType(TypeRegistry& types, Allocator& allocator,
                                  const TypeSchema& schema, TypeMatch matches) noexcept;

private:
    // 경로 한쪽(소스 또는 대상)을 푼 결과다. instanced는 경로 단계마다 InstancedStruct·PropertyBag
    // 단계의 담긴 형식이다.
    struct Side {
        TypeLease root;
        ValueLocation location;
        PathStep steps[MaxPropertyPathSteps];
        TypeId instanced[MaxPropertyPathSteps];
        usize stepCount = 0;
        // 객체 소스(문맥 data 클래스·interface) 통째다. 객체의 멤버면 거짓이고 아래 단계가 있다.
        bool object = false;
        // 소스가 거치는 객체 단계의 template pool 구간이다(12.10절). 있으면 root·steps·location은
        // 마지막 객체의 클래스와 그 안의 경로다.
        usize objectHopsBegin = 0;
        usize objectHopsCount = 0;
    };

    // 묶음에 넣을 복사 하나다. 정렬 키는 sortKeys_의 [keyBegin, keyBegin + keyCount)이고 order는
    // 같은 키의 안정 순서다.
    struct PendingCopy {
        StateTreePropertyCopy copy;
        uint32 keyBegin = 0;
        uint32 keyCount = 0;
        uint32 order = 0;
    };

    // 대상 노드 하나의 binding 입력이다(에셋 binding 또는 문맥 자동 binding).
    struct BindingInput {
        Guid sourceId;
        Span<const StateTreeBindingSegment> sourceSegments;
        Span<const StateTreeBindingSegment> targetSegments;
        // None이 아니면 소스는 그 task의 끝남이다(9.12절).
        StateTreeTaskCompletionCondition completion = StateTreeTaskCompletionCondition::None;
    };

    // InstancedStruct·PropertyBag 단계 형식을 경로 글자 만들기에 준다(FormatPropertyPath — 진단
    // 전용).
    class InstancedTypes final : public PathInstancedTypeResolver {
    public:
        InstancedTypes(TypeRegistry& types, const TypeId* instanced, usize count) noexcept
            : types_(types), instanced_(instanced), count_(count) {
        }

        Result<void> InstancedType(PropertyPath prefix, TypeLease& out) noexcept override;

    private:
        TypeRegistry& types_;
        const TypeId* instanced_;
        usize count_;
    };

    // 지금 푸는 binding 대상이다: 노드 instance 또는 상태 매개변수(8.4절).
    struct Target {
        explicit Target(Allocator& allocator) noexcept : label(allocator) {
        }

        // 노드 번호다(상태 매개변수면 무효 값).
        uint16 node = StateTreeIndex16::InvalidValue;
        // 대상의 binding id다.
        Guid id;
        // 볼 수 있는 소스를 정하는 노드다: 대상 노드 자신이고, property function이면 뿌리
        // 주인이다(상태 매개변수면 무효 값 — 10.7절).
        uint16 scopeNode = StateTreeIndex16::InvalidValue;
        // 대상이 속한 상태다(전역 노드는 NoEditorParent).
        uint16 state = StateTreeCompiler::NoEditorParent;
        // 대상 struct의 형식과 기본값이다(template 기본값 표가 가진다).
        const TypeLease* type = nullptr;
        const void* value = nullptr;
        // 진단 글자다: "node (이름)" 또는 "state (이름) parameters".
        String label;

        bool IsParameters() const noexcept {
            return node == StateTreeIndex16::InvalidValue;
        }

        // 보이는 범위가 상태 매개변수의 것인지다(그것이 쓰는 함수도 참이다).
        bool InParametersScope() const noexcept {
            return scopeNode == StateTreeIndex16::InvalidValue;
        }
    };

    enum class SourceKind : uint8 {
        Context,
        Node,
        GlobalParameters,
        StateParameters,
        StateEvent,
        TransitionEvent
    };

    // 기본값에 든 ref 하나다(노드의 property ref 또는 매개변수 ref).
    struct ReferenceValue {
        // 받는 형식이다. 매개변수 ref면 비고 parameterType 하나다.
        Span<const StateTreePropertyRefType> nodeTypes;
        StateTreePropertyRefType parameterType;
        bool optional = false;
        StateTreeIndex16* index = nullptr;

        Span<const StateTreePropertyRefType> Types() const noexcept {
            return parameterType.kind == ValueKind::Opaque
                       ? nodeTypes
                       : Span<const StateTreePropertyRefType>(&parameterType, 1);
        }
    };

    // 찾은 binding 소스다.
    struct Source {
        explicit Source(Allocator& allocator) noexcept : name(allocator) {
        }

        SourceKind kind = SourceKind::Context;
        // Node는 노드 번호, StateParameters·StateEvent는 상태 번호, TransitionEvent는 전환
        // 번호다.
        uint16 index = 0;
        StateTreeDataHandle handle;
        // InstancedStruct 단계 형식을 맞출 기본값이다(문맥 data·event는 nullptr — 세그먼트의
        // instancedType을 쓴다).
        const void* value = nullptr;
        String name;

        bool IsEvent() const noexcept {
            return kind == SourceKind::StateEvent || kind == SourceKind::TransitionEvent;
        }
    };

    static BindingInput InputOf(const StateTreePropertyBinding& binding) noexcept;
    // id의 대상 순번(노드 번호, 그 뒤 상태 번호, 그 뒤 전환 번호)이다. 없거나 대상이 될 수 없으면
    // 로그·Fail 뒤 거짓이다.
    bool FindTarget(const Guid& id, usize& target) noexcept;
    // 순번의 대상을 target_에 연다. 데이터가 없는 노드·빈 매개변수는 거짓이다.
    bool OpenTarget(usize index) noexcept;
    const PropertyBag& StateParameters(uint16 state) const noexcept;

    // target_의 binding을 풀고 묶음을 붙인다. bindings는 그것을 대상으로 하는 에셋 binding
    // 번호다(에셋 순).
    Result<void> CompileTarget(Span<const uint32> bindings) noexcept;
    // binding 하나를 풀어 inputs·outputs에 더한다. 데이터 오류는 로그·Fail 뒤 성공이다.
    Result<void> CompileBinding(const BindingInput& binding, Array<PendingCopy>& inputs,
                                Array<PendingCopy>& outputs) noexcept;
    // 소스 id를 문맥 data·매개변수·event·노드로 찾아 root lease와 자리를 정한다. 데이터 오류는
    // 거짓이다.
    Result<bool> OpenSource(const BindingInput& binding, Side& side, Source& source) noexcept;
    // state가 NoEditorParent면 전역 매개변수다.
    Result<bool> OpenParameterSource(uint16 state, const BindingInput& binding, Side& side,
                                     Source& source) noexcept;
    // 소스 id가 상태의 필요 event나 OnEvent 전환의 event면 채운다(9.4절). found는 event 소스인지다.
    Result<void> OpenEventSource(const Guid& sourceId, Side& side, Source& source,
                                 bool& found) noexcept;
    // 푼 event 경로가 payload 안으로 들어가면 서술이 그 형식을 보장하는지 본다. 데이터 오류는
    // 거짓이다.
    Result<bool> CheckEventPayload(Side& side, const Source& source) noexcept;
    // 세그먼트를 Core 경로로 바꾸고 InstancedStruct 단계 형식을 채운다(value가 있으면 값에서 —
    // 7.6절 0). 데이터 오류는 거짓이다.
    bool ConvertPath(Span<const StateTreeBindingSegment> segments, const void* value,
                     Side& side) noexcept;
    // 값에 담긴 묶음의 배치가 지금 등록된 것이 아니면 거짓이다(로그·Fail).
    bool FillInstancedFromValue(Side& side, const void* value) noexcept;
    // 경로를 푼다. 데이터 실패는 로그·Fail 뒤 거짓, 할당 실패만 Failure다.
    Result<bool> ResolveSide(Side& side) noexcept;
    // 풀지 못한 경로를 알린다. 할당 실패면 Failure, 그 밖은 로그·Fail 뒤 거짓이다.
    Result<bool> ReportUnresolved(StringView path, ErrorCode code,
                                  PropertyPathError reason) noexcept;
    // Input 필수·Context 자동 binding이다(대상 instance 형식의 최상위 멤버 — 7.6절).
    Result<void> CheckUsage(const TypeLease& instanceType, Span<const uint32> bindings,
                            Array<PendingCopy>& inputs, Array<PendingCopy>& outputs) noexcept;
    Result<void> BindContext(const FieldSchema& field, Array<PendingCopy>& inputs,
                             Array<PendingCopy>& outputs) noexcept;
    // 정렬해 template 복사 표에 붙이고 묶음 번호를 준다(빈 목록은 무효 번호). functions는 입력
    // 묶음이 복사 앞에 부를 함수 범위만 채운 것이다.
    Result<void> AppendBatch(Array<PendingCopy>& copies, const StateTreeCopyBatch& functions,
                             StateTreeIndex16& batch) noexcept;
    // 값 자리 단계를 template pool에 붙이고 끝 값을 채운다. 데이터 오류(pool 상한)는 거짓이다.
    Result<bool> AppendEnd(Side& side, PropertyCopyEnd& end) noexcept;
    Result<bool> AppendSteps(Span<const ValueLocationStep> steps, uint16& begin,
                             uint8& count) noexcept;
    // side의 root와 담긴 형식 lease를 template에 옮긴다.
    Result<void> HoldTypes(Side& side) noexcept;
    Result<void> AppendSortKeys(Side& target, PendingCopy& pending) noexcept;
    // 푼 경로의 단계마다 visit(단계, 그 단계가 찾은 struct의 멤버 순번, 필드 스키마)를 부른다.
    // InstancedStruct 단계의 lease를 쓰므로 AppendEnd 앞에서만 부른다. visit의 오류면 멈춘다.
    template <class Visit>
    Result<void> VisitPathFields(Side& side, Visit&& visit) noexcept;

    // ---- StateTreeBindingObjects.cpp (12.10절)
    // 소스 경로를 푼다. 객체 참조를 지나 더 들어가면 객체 단계를 template pool에 붙이고 side를
    // 마지막 객체의 것으로 바꾼다. info의 이름에는 지나온 경로를 잇는다. 데이터 오류는 거짓이다.
    Result<bool> ResolveSource(const BindingInput& binding, Side& side, Source& info) noexcept;
    // side 경로의 앞 count 단계를 푼다. inObject면 root가 클래스다.
    Result<void> ResolvePrefix(Side& side, bool inObject, usize count,
                               PropertyPathFailure* failure) noexcept;
    // 푼 참조의 대상 클래스를 연다. instanced는 세그먼트가 적은 파생 클래스다(없으면 빈 값).
    // 데이터 오류는 로그·Fail 뒤 거짓이다.
    Result<bool> OpenReferencedClass(TypeId target, TypeId instanced, StringView reference,
                                     TypeLease& type) noexcept;
    Result<bool> AppendObjectHop(Side& side, const StateTreeObjectHop& hop) noexcept;
    // 객체와 그 ObjectRef 멤버를 참조 대상에 넣는 복사를 정한다. 다른 소스면 거짓이다.
    bool DecideObject(const Side& source, const Side& target,
                      PropertyCopyRules::Decision& decision) noexcept;

    // ---- StateTreeBindingReferences.cpp (8.7절)
    // 끝 값이 property ref나 매개변수 ref 하나인지다.
    static bool IsReference(const ValueLocation& location) noexcept;
    static bool IsParameterReference(const ValueLocation& location) noexcept;
    // 노드 instance의 property ref 멤버, 매개변수 묶음의 매개변수 ref 멤버인지다.
    static bool IsReferenceField(const FieldSchema& field) noexcept;
    static bool IsParameterReferenceField(const FieldSchema& field) noexcept;
    // side의 값이 property ref·매개변수 ref이거나 그것을 담는 struct인지다(안쪽 struct와 컨테이너의
    // 값까지).
    Result<bool> HoldsReference(const Side& side) noexcept;
    // 대상이 property ref인 binding이다: 참조를 표에 넣고 번호를 대상 기본값에 쓴다. 데이터 오류는
    // 로그·Fail 뒤 성공이다.
    Result<void> CompileReference(Side& target, Side& source, const Source& info) noexcept;
    // ref 종류가 놓인 자리에 맞는지다. 아니면 로그·Fail 뒤 거짓이다.
    bool CheckReferencePlaces(const Side& target, const Side& source, const Source& info) noexcept;
    // 소스가 노드의 property ref면 그 번호를 이어 쓴다.
    void ChainReference(const ReferenceValue& reference, const Side& target, const Side& source,
                        const Source& info) noexcept;
    // 소스 자리의 참조 번호다(같은 자리가 이미 있으면 그 번호). 무효 값은 로그·Fail 뒤다.
    Result<StateTreeIndex16> AppendReference(Side& source, const Source& info,
                                             const StateTreePropertyRefType& type,
                                             PropertyCopyKind kind, bool indirect) noexcept;
    StateTreeIndex16 FindReference(const Side& source, const Source& info) const noexcept;
    // 경로의 어느 멤버가 BindOutput인지다(UE IsPropertyAccessibleForPropertyRef).
    Result<bool> PassesOutput(Side& side) noexcept;
    // 최상위 ref 멤버의 용도 플래그와, 묶이지 않은 필수 ref를 본다. required가 거짓이면 번호만
    // 비운다(Subtree 매개변수 — 부르는 쪽이 채운다).
    Result<void> CheckReferenceField(const TypeLease& instanceType, const FieldSchema& field,
                                     bool bound, bool required) noexcept;
    // 상태 매개변수의 최상위 매개변수 ref 멤버를 모두 본다.
    Result<void> CheckParameterReferences(Span<const uint32> bindings) noexcept;
    // side의 끝 값(ref)이다. 기본값에 그 자리가 없으면(배열 원소 등) index가 nullptr이다.
    static ReferenceValue ReferenceIn(const Side& side, const void* value) noexcept;
    // 최상위 멤버 field를 대상으로 하는 binding이 있는지다(안쪽을 가리켜도 참이다).
    bool IsFieldBound(Span<const uint32> bindings, const Guid& field) const noexcept;
    void ReportIncompatibleReference(const Side& target, const Side& source,
                                     const Source& info) noexcept;

    // ---- StateTreeBindingDelegates.cpp (9.12절)
    static bool IsDispatcher(const ValueLocation& location) noexcept;
    static bool IsListener(const ValueLocation& location) noexcept;
    static bool IsListenerField(const FieldSchema& field) noexcept;
    // side의 끝 값 주소다. 기본값에 그 자리가 없으면(배열 원소 등) nullptr이다.
    static void* DefaultIn(const Side& side, const void* value) noexcept;
    static bool IsDelegateType(const ValueType& type) noexcept;
    // type이 dispatcher·listener이거나 그것을 담는 struct인지다(안쪽 struct와 컨테이너의 값까지).
    // InstancedStruct에 담긴 형식은 값마다 달라 보지 않는다.
    Result<bool> HoldsDelegate(const ValueType& type) noexcept;
    Result<bool> HoldsDelegate(const TypeSchema& schema) noexcept;
    Result<bool> HoldsDelegate(const Side& side) noexcept;
    // schema의 멤버가 담는 struct 형식을 seen에 한 번씩 더한다. 참이면 matches인 멤버가 있다.
    static Result<bool> CollectInnerStructs(const TypeSchema& schema, TypeMatch matches,
                                            Array<TypeId>& seen) noexcept;
    // binding이 닿지 않는 실행 runtime data에 property ref나 delegate가 있으면 Error다(10.8절).
    Result<void> CheckExecutionRuntimeData() noexcept;
    // 모든 노드 기본값의 dispatcher·listener를 비운다(에셋 기본값에 실행 중 값을 대입했으면 옛
    // 번호가 들어 있다). 안쪽 struct와 배열 원소의 것도 비운다.
    Result<void> ResetDelegates() noexcept;
    // side까지의 자리에 있는 schema struct의 것을 비운다. side의 경로는 끝나면 그대로다.
    Result<void> ResetDelegatesIn(const TypeSchema& schema, const void* instance,
                                  Side& side) noexcept;
    // side의 끝 값(type)을 비운다. 거짓은 그 자리가 없다(배열 끝).
    Result<bool> ResetDelegateAt(const ValueType& type, const void* instance, Side& side) noexcept;
    // 대상이 listener이거나 completion이 있는 binding이다. 데이터 오류는 로그·Fail 뒤 성공이다.
    Result<void> CompileListener(const BindingInput& binding, Side& target) noexcept;
    // 소스 dispatcher의 번호다(처음이면 새 번호를 준다). 무효 값은 로그·Fail 뒤다. 전환은
    // 접근 규칙을 보지 않는다(checkVisible 거짓).
    Result<StateTreeIndex16> FindDispatcher(const BindingInput& binding, StringView targetText,
                                            bool checkVisible) noexcept;
    Result<StateTreeIndex16> FindCompletionDispatcher(const BindingInput& binding,
                                                      StringView targetText,
                                                      bool checkVisible) noexcept;
    // 새 번호다. dispatcher는 번호를 쓸 기본값 자리다(task의 끝남은 nullptr).
    Result<StateTreeIndex16> AddDispatcher(const StateTreeDelegateDispatcher* dispatcher) noexcept;
    // 전환의 binding이다: OnDelegate 전환이 들을 번호를 정한다.
    Result<void> CompileTransition(uint16 transition, Span<const uint32> bindings) noexcept;
    void ReportListenerUsage(StringView path) noexcept;
    void ReportDelegateCopy(StringView path) noexcept;
    void ReportBadDispatcher(StringView target, StringView source) noexcept;
    void ReportBadCompletion() noexcept;
    void ReportNoDelegate(StringView path) noexcept;
    void ReportTooManyDelegates() noexcept;

    // ---- StateTreeBindingAnyEnum.cpp (11.8절)
    static bool IsAnyEnum(const ValueLocation& location) noexcept;
    // enum 소스를 StateTreeAnyEnum 대상에 넣는 복사로 만든다: 대상의 enum이 소스와 같은지 보고,
    // 대상 경로를 value까지 늘리고, decision을 채운다. 데이터 오류는 로그·Fail 뒤 거짓이다.
    Result<bool> OpenAnyEnum(const BindingInput& binding, const Side& source, StringView sourceText,
                             Side& target, PropertyCopyRules::Decision& decision) noexcept;

    // ---- StateTreeBindingCompiler.cpp
    void ReportNotVisible(StringView target, StringView source) noexcept;
    // 소스가 property function의 결과인지다.
    bool IsFunctionResult(const Source& source) const noexcept;
    // condition·consideration·property function 노드(대상)인지다.
    bool IsEvaluationNode(uint16 node) const noexcept;
    bool IsEvaluationTarget() const noexcept;
    // target_ 보이는 범위의 자리다. 매개변수의 범위면 부르지 않는다.
    StateTreeCompiler::NodeRole ScopeRole() const noexcept;
    // 출력 binding을 받지 않는 대상 노드의 진단 이름이다.
    StringView EvaluationKindName() const noexcept;
    // consideration이 자기 상태의 매개변수·event를 읽으면 Warning이다(SRD76).
    void WarnOwnStateSource(const Source& source) const noexcept;
    // 소스가 target_보다 먼저 갱신되는지다(UE GetBindableStructs — 7.5·8.4절).
    bool IsVisible(const Source& source) const noexcept;
    bool IsNodeVisible(uint16 sourceNode) const noexcept;
    // ancestor가 target_ 상태의 조상인지다(자기 자신은 아니다).
    bool IsBelowState(uint16 ancestor) const noexcept;

    // 진단 글자다(할당이 실패하면 짧아진다).
    String PathText(const Side& side) noexcept;
    String SideText(StringView owner, const Side& side) noexcept;
    StringView NodeName(uint16 nodeIndex) const noexcept;
    // 필드의 실효 이름이다(도구 이름, 없으면 C++ 이름).
    static StringView FieldName(const FieldSchema& field) noexcept;
    void ReportTooManyCopies() noexcept;

    StateTreeCompiler& compiler_;
    StateTreeTemplate& template_;
    TypeRegistry& types_;
    Allocator& allocator_;
    Target target_;
    // 대상 경로 정렬 키다(멤버 스키마 순번 << 32 | 원소 index + 1 — 원소 아님은 0).
    Array<uint64> sortKeys_;
    uint32 nextOrder_ = 0;
    // "too many property copies"를 이미 알렸는지다(한 번만 알린다).
    bool copiesExceeded_ = false;
    // 번호마다 그것을 쓴 dispatcher 기본값 자리다(task의 끝남은 nullptr).
    Array<const StateTreeDelegateDispatcher*> dispatchers_;
    usize listenerCount_ = 0;
    bool delegatesExceeded_ = false;
};

template <class Visit>
Result<void> StateTreeBindingCompiler::VisitPathFields(Side& side, Visit&& visit) noexcept {
    StructView view = side.root.Struct();
    usize instancedAt = 0;
    for (usize index = 0; index < side.stepCount; ++index) {
        const PathStep& step = side.steps[index];
        const usize member = view.FieldIndex(step.fieldId);
        const FieldSchema& field = view.Schema().fields[member];
        Result<void> visited = visit(step, member, field);
        if (!visited || index + 1 == side.stepCount) {
            return visited;
        }

        // 풀기가 성공한 경로라 다음 단계는 struct 멤버이거나 InstancedStruct·PropertyBag에 담긴
        // 형식이다.
        const ValueType value = step.selector == PathSelector::Index ? field.element : field.value;
        if (value.kind == ValueKind::Struct) {
            view = view.FieldStruct(member);
        } else {
            view = side.location.InstancedLeases()[instancedAt++].Struct();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
