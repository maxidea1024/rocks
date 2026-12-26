#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTree.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeStateTarget.h>
#include <StateTree/StateTreeExternalDataHandle.h>
#include <StateTree/StateTreeLinker.h>
#include <StateTree/StateTreeSchema.h>
#include <StateTree/StateTreeState.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTransition.h>

namespace rocks {

class StateTreeParameterOverrides;

// template 노드 번호 상한이다(16 bit — 0xFFFF는 무효 번호).
inline constexpr usize StateTreeMaxNodes = StateTreeIndex16::InvalidValue;

// StateTree 에셋 하나를 template으로 컴파일한다(UE FStateTreeCompiler — Docs/Design/StateTree
// 3.7절). BuildStateTreeTemplate가 스택에 하나 만들어 Compile을 한 번 부른다. template·실행 노드·
// 빌드 문맥의 friend다.
//
// 오류 규칙: 데이터 오류는 로그하고 Fail로 첫 코드를 기억한 뒤 같은 단계를 이어 간다(단계 끝
// EndStage가 실패로 바꾼다). 이어 갈 수 없는 오류(할당·빌리기 실패, 번호가 넘침)만 Failure로
// 돌려준다.
class StateTreeCompiler {
public:
    StateTreeCompiler(ObjectRegistry& assets, const ObjectAccessContext& access,
                      Allocator& allocator) noexcept;

    Result<SharedPtr<const StateTreeTemplate>> Compile(ObjectHandle tree) noexcept;

private:
    friend class StateTreeBuildContext;
    friend class StateTreeLinker;
    friend class StateTreeBindingCompiler;

    // 편집 부모가 없는 상태(맨 위)의 editorParent 값이다.
    static constexpr uint16 NoEditorParent = StateTreeStateHandle::InvalidIndex;

    // 상태 하나의 enter condition·전환·consideration, 전환 하나의 condition 수 상한이다(uint8 범위
    // 칸).
    static constexpr usize MaxListItems = NumericLimits<uint8>::Max();

    // 빌린 에셋 하위 객체다. object는 borrow가 사는 동안만 쓴다.
    template <class T>
    struct Opened {
        Borrow<T> borrow;
        const T* object = nullptr;
    };

    // template 상태 하나의 컴파일 자료다(states_와 같은 번호).
    struct StateBuild {
        ObjectHandle handle;
        Opened<StateTreeState> source;
        // 편집 부모 상태 번호다(UE UStateTreeState::Parent — frame 안 부모와 다를 수 있다).
        uint16 editorParent = NoEditorParent;
        uint16 frame = 0;
        // 활성 자리 첫 번호다(부모 첫 번호 + 부모 자리 수).
        uint16 firstSlot = 0;
        // 완료 mask 다음 bit다(자식의 시작 bit).
        uint32 completionEndBit = 0;
        // 매개변수 입력이 쓰는 함수 노드 범위다(없으면 둘이 같다).
        uint16 functionsBegin = 0;
        uint16 functionsEnd = 0;
    };

    // 둘째 차례가 볼 상태와 그 편집 부모다(맨 위면 빈 handle).
    struct SubtreeCandidate {
        ObjectHandle state;
        // 번호를 받는 가장 가까운 편집 조상이다(맨 위면 빈 handle).
        ObjectHandle parent;
        // 연결 상태의 자식 묶음 안이다.
        bool belowLinked = false;
    };

    // template text_ 안 노드 이름 위치다(nodes_와 같은 번호).
    struct NodeText {
        uint32 begin = 0;
        uint32 size = 0;
    };

    // 완료 묶음 하나의 mask다(UE MakeCompletionTasksMask 결과).
    struct CompletionMask {
        uint32 mask = 0;
        uint8 bufferIndex = 0;
        uint8 bitsOffset = 0;
        uint32 endBit = 0;
    };

    // 진단 자리다(오류가 날 때만 글자로 만든다 — WhereText). state가 NoEditorParent면 전역 task
    // 묶음, transition이 있으면 그 상태의 전환이다. node가 있으면 그 이름의 노드다.
    struct DiagnosticPlace {
        uint16 state = NoEditorParent;
        ObjectHandle transition;
        StringView node{};
    };

    // 노드가 놓인 자리 종류다(binding 소스 접근 규칙 — Docs/Design/StateTree 7.5절).
    enum class NodeRole : uint8 {
        Evaluator,
        GlobalTask,
        StateTask,
        EnterCondition,
        TransitionCondition,
        Consideration,
        PropertyFunction
    };

    // 노드 하나의 자리다(template nodes_와 같은 번호). state는 상태 노드의 상태 번호(전역 노드는
    // NoEditorParent)다. transition은 전환 condition의 전환 번호(그 밖은 무효)다.
    struct NodeBuild {
        NodeRole role = NodeRole::Evaluator;
        uint16 state = NoEditorParent;
        StateTreeIndex16 transition;
        // 이 노드의 입력이 쓰는 함수 노드 범위다(없으면 둘이 같다).
        uint16 functionsBegin = 0;
        uint16 functionsEnd = 0;
        // 함수만 쓴다: 직접 주인(binding 대상)의 id와, 거슬러 올라간 뿌리 주인 노드(상태
        // 매개변수면 무효)다. state·transition은 뿌리 주인의 것이다.
        Guid owner;
        StateTreeIndex16 rootNode;
    };

    // 에셋 property function 하나의 컴파일 자료다(에셋 배열 순서 — 빈 항목과 빈 id는 알리고 뺀다).
    struct FunctionBuild {
        ObjectHandle handle;
        Opened<StateTreePropertyFunction> source;
        // 이 함수를 소스로 쓰는 binding의 대상이다(없으면 빈 id).
        Guid owner;
        bool created = false;
    };

    // 함수를 소스로 하는 binding 하나다.
    struct FunctionLink {
        Guid owner;
        // binding의 에셋 순번이다.
        uint32 order = 0;
        uint32 function = 0;
    };

    // 함수들의 뿌리 주인이다. count는 지금까지 만든 함수 수다.
    struct FunctionRoot {
        uint16 state = NoEditorParent;
        StateTreeIndex16 transition;
        StateTreeIndex16 node;
        uint32 count = 0;
        // 상한을 넘어 이미 알렸다.
        bool exceeded = false;
    };

    // 완료 묶음의 task들이다(bit i = i번째 task).
    struct CompletionTasks {
        uint32 consideredMask = 0;
        uint32 count = 0;
        uint8 enabledCount = 0;

        void Add(const StateTreeTask& task) noexcept;
    };

    // 식 목록의 들여쓰기를 이어 적는다: 항의 DeltaIndent는 다음 항과의 차이이고 마지막 항은 0까지
    // 닫는다.
    struct ExpressionIndents {
        int8* previous = nullptr;
        int32 previousIndent = 0;

        // 첫 항은 0, 나머지는 상한으로 자른 편집 값이다.
        static int32 Clamp(bool first, uint8 indent) noexcept {
            const uint32 clamped =
                indent < StateTreeMaxExpressionIndent ? indent : StateTreeMaxExpressionIndent;
            return first ? 0 : static_cast<int32>(clamped);
        }

        void Add(int8& deltaIndent, int32 indent) noexcept {
            Link(indent);
            previous = &deltaIndent;
            previousIndent = indent;
        }

        void Close() noexcept {
            Link(0);
        }

        void Link(int32 indent) noexcept {
            if (previous != nullptr) {
                *previous = static_cast<int8>(indent - previousIndent);
            }
        }
    };

    // 0단계(SR2a — 6.2·6.3절): 스키마 열기와 문맥 data 번호.
    Result<void> OpenSchema() noexcept;
    Result<void> CreateContextData() noexcept;
    // 문맥·외부 data 형식을 연다(클래스·struct·interface). 등록되지 않았으면 NotFound, enum이면
    // TypeMismatch다(로그는 부른 쪽).
    Result<TypeLease> AcquireDataType(TypeId type) noexcept;
    void ReportDataLimit() noexcept;

    // 매개변수(8.3절): 전역 묶음 사본과 매개변수 id 테이블. owner는 상태 번호(전역은
    // NoEditorParent)다.
    Result<void> CreateGlobalParameters() noexcept;
    // 상태 매개변수의 기본값이다. 연결 상태는 불리는 쪽(Subtree의 매개변수나 에셋의 전역
    // 매개변수)의 서술과 값에 parameterOverrides의 값을 얹는다(SRD84).
    Result<PropertyBag> MakeStateParameters(uint16 stateIndex) noexcept;
    // source의 사본에 own의 바꾼 값을 얹는다.
    Result<PropertyBag> MakeLinkedParameters(uint16 stateIndex, PropertyBag& own,
                                             const PropertyBag& source, StringView targetKind,
                                             const String& target) noexcept;
    // 상태의 매개변수가 binding의 대상이나 소스인지다.
    bool AreParametersBound(const StateTreeState& state) const noexcept;
    // values에서 ids의 값을 parameters로 옮긴다. 맞지 않는 id는 Warning이다. targetKind와 target은
    // 진단이 말하는 불리는 쪽의 종류와 이름이다.
    Result<void> ApplyParameterOverrides(StateTreeParameterOverrides& overrides,
                                         const DiagnosticPlace& where, Span<const Guid> ids,
                                         PropertyBag& values, PropertyBag& parameters,
                                         StringView targetKind, const String& target) noexcept;
    Result<PropertyBag> CopyParameters(const PropertyBag& parameters, const Guid& id,
                                       uint16 owner) noexcept;
    const StateTreeTemplate::IdEntry* FindParameters(const Guid& id) const noexcept;

    // 외부 data 연결(StateTreeLinker가 부른다 — 6.4절)과 모든 노드 뒤 스키마 연결.
    Result<StateTreeExternalDataHandle>
    LinkExternalData(TypeId type, StateTreeExternalDataRequirement requirement) noexcept;
    // 연결 실패를 세고 code를 돌려준다. fatal이면 이어 갈 수 없는 오류로도 기억한다.
    ErrorCode FailLink(ErrorCode code, bool fatal = false) noexcept;
    // 노드가 나란히 돌릴 에셋이다(StateTreeLinker가 부른다 — 11.17절).
    Result<void> LinkNodeTree(ObjectHandle asset) noexcept;
    Result<PropertyBag> LinkNodeTreeParameters(ObjectHandle asset, const PropertyBag& values,
                                               Span<const Guid> overrides) noexcept;
    void LogDataLimit() const noexcept;
    Result<void> LinkSchema() noexcept;

    // 1단계: 상태 번호(UE CreateStates·CreateStateRecursive).
    Result<void> CreateStates() noexcept;
    Result<void> CreateState(ObjectHandle handle, Opened<StateTreeState> source,
                             uint16 editorParent, StateTreeStateHandle parent,
                             uint32 depth) noexcept;
    void CheckStateSupported(ObjectHandle handle, const StateTreeState& state) noexcept;
    void CheckStateAllowed(ObjectHandle handle, const StateTreeState& state) noexcept;
    // 스키마가 완료 방식을 막으면 Any다(UE AllowTasksCompletion).
    StateTreeTaskCompletionType CompletionControl(StateTreeTaskCompletionType asset) const noexcept;
    // 위계 전체에서 Subtree를 찾아 frame 뿌리로 번호를 준다(10.9절).
    Result<void> CreateSubtrees() noexcept;
    Result<void> FindSubtrees(Array<SubtreeCandidate>& subtrees) noexcept;
    Result<void> VisitSubtreeCandidate(const SubtreeCandidate& candidate,
                                       HashSet<ObjectHandle>& visited,
                                       Array<SubtreeCandidate>& stack) noexcept;
    Result<void> BuildStateIds() noexcept;
    // 연결 상태의 대상을 푼다(10.9·10.10절).
    Result<void> LinkStates() noexcept;
    void LinkState(uint16 stateIndex) noexcept;
    Result<void> LinkAsset(uint16 stateIndex) noexcept;
    // target을 부르는 에셋 목록에 넣고 그 번호를 준다. 데이터 오류(로그·Fail 뒤)는 무효 번호
    // 성공이다.
    Result<StateTreeIndex16> AddLinkedAsset(ObjectHandle target,
                                            const DiagnosticPlace& where) noexcept;

    // 2·3단계: evaluator와 전역 task.
    Result<void> CreateEvaluators() noexcept;
    Result<void> CreateGlobalTasks() noexcept;

    // 4단계: 상태 task와 매개변수 자리.
    Result<void> CreateStateTasksAndParameters() noexcept;
    Result<void> CreateStateTasks(uint16 stateIndex) noexcept;

    // 5·6단계: enter condition·전환·condition 식.
    Result<void> CreateStateTransitions() noexcept;
    Result<void> CreateTransition(uint16 stateIndex, ObjectHandle handle) noexcept;
    Result<bool> CreateConditions(uint16 stateIndex, Span<const ObjectHandle> conditions,
                                  const DiagnosticPlace& where, uint16& begin,
                                  uint8& count) noexcept;
    void CheckTransitionSupported(const StateTreeTransition& transition,
                                  const DiagnosticPlace& where) noexcept;
    // 상태가 정한 tick 간격을 옮긴다(9.13절). 잘못된 값은 Error·Fail이고, 스키마가 허락하지 않으면
    // Warning 뒤 쓰지 않는다.
    void SetCustomTickRate(uint16 stateIndex, const StateTreeState& state,
                           StateTreeCompactState& compact) noexcept;
    // 지연 값을 옮긴다(9.11절). 담을 수 없는 값은 Error와 Fail이다(SRD65).
    void SetTransitionDelay(const StateTreeTransition& transition, const DiagnosticPlace& where,
                            StateTreeCompactTransition& compact) noexcept;
    // event 서술(9.3절): 상태의 필요 event와 OnEvent 전환의 event다. 데이터 오류는 로그·Fail 뒤
    // 성공이다.
    Result<void> CreateStateEvents() noexcept;
    Result<void> CompileEventDesc(const StateTreeEventDesc& desc, const DiagnosticPlace& where,
                                  StateTreeCompactEventDesc& compact) noexcept;
    Result<void> CreateTransitionEvent(const StateTreeTransition& transition,
                                       const DiagnosticPlace& where,
                                       StateTreeCompactTransition& compact) noexcept;
    // 전환의 event를 대상 상태도 쓸 수 있는지다(UE IsSubsetOfAnotherDesc — 하위 태그도 거부한다).
    Result<bool> AreEventsCompatible(const StateTreeCompactEventDesc& state,
                                     const StateTreeCompactEventDesc& transition) noexcept;
    // stateIndex를 기준으로 link를 푼다. 전역 노드면 NoEditorParent다. 오류는 Error·Fail 뒤
    // InvalidArgument다.
    Result<StateTreeStateTarget> ResolveLink(uint16 stateIndex, const StateTreeStateLink& link,
                                             const DiagnosticPlace& where) noexcept;
    uint16 NextSelectableSibling(uint16 stateIndex) const noexcept;
    uint16 EditorRoot(uint16 stateIndex) const noexcept;

    // 6b단계(SR4a — 10.5절): 상태의 weight와 consideration 식.
    Result<void> CreateStateConsiderations() noexcept;
    Result<void> CreateConsiderations(uint16 stateIndex) noexcept;
    void SetStateWeight(uint16 stateIndex) noexcept;
    // 부모가 utility로 자식을 고르지 않는데 consideration이 있으면 Warning이다.
    void CheckConsiderationsUsed(uint16 stateIndex) const noexcept;

    // 6c단계(SR4b1 — 10.7절): 대상(노드 번호 순, 그 뒤 상태 매개변수)마다 그 binding이 쓰는 함수를
    // 쓰이는 것부터 만든다.
    Result<void> CreatePropertyFunctions() noexcept;
    Result<void> OpenPropertyFunctions() noexcept;
    // 함수마다 주인을 정한다. 주인이 둘이면 Error다.
    Result<void> LinkPropertyFunctions() noexcept;
    // owner의 binding이 쓰는 함수를 만들고 그 노드 범위를 준다.
    Result<void> CreateFunctionsOf(const Guid& owner, FunctionRoot root, uint16& begin,
                                   uint16& end) noexcept;
    Result<void> CreateFunctionInputs(const Guid& owner, FunctionRoot& root) noexcept;
    // 만들지 않은 함수를 알린다: 쓰이지 않으면 Warning, 자기 입력으로 되돌아오면 Error다.
    void ReportUncreatedFunctions() noexcept;
    // id의 에셋 함수다(없으면 nullptr).
    const FunctionBuild* FindFunction(const Guid& id) const noexcept;

    // 7단계: 노드 하나. 데이터 오류(로그·Fail 뒤)는 null 성공이다.
    Result<StateTreeRuntimeNode*> CreateNode(ObjectHandle handle, const StateTreeNode& node,
                                             StateTreeNodeKind kind,
                                             StateTreeDataHandle slot) noexcept;
    Result<StateTreeRuntimeNode*> CreateTask(ObjectHandle handle, const StateTreeTask& task,
                                             StateTreeDataHandle slot) noexcept;
    // 노드가 돌려주지 않은 연결 실패를 알리고 Fail한다(6.4절).
    void ReportIgnoredLinkFailure(StringView nodeName) noexcept;
    Result<void> CopyInstanceDefaults(const StateTreeNode& node, StateTreeRuntimeNode& runtime,
                                      StringView nodeName, StateTreeDataHandle slot) noexcept;
    Result<void> CopyExecutionRuntimeDefaults(const StateTreeNode& node,
                                              StateTreeRuntimeNode& runtime,
                                              StringView nodeName) noexcept;
    // defaults의 사본을 out에 만든다. 없거나 데이터 오류(로그·Fail 뒤)면 out은 빈 값이다.
    // dataName은 진단이 부르는 이름이다.
    Result<void> CopyDefaults(const StateTreeInstanceDefaults& defaults, StringView nodeName,
                              StringView dataName, StateTreeInstanceValue& out) noexcept;
    Result<StateTreeIndex16> AddInstanceTemplate(StateTreeInstanceValue value) noexcept;

    // 8단계: id 검사(종류 사이 — 6.3절)와 노드·문맥 data 이름 확정.
    void CheckIds() noexcept;
    // event 소스 id(9.4절)와 노드가 되지 않은 함수의 id(10.7절)가 다른 id와 겹치지 않는지다.
    void CheckSourceId(const Guid& id, StringView kind, const String& name) noexcept;
    void FinishNodeNames() noexcept;

    // 9단계(SR1b): 상태 이름·실행 마커·평가 범위 배치(UE UpdateRuntimeFlags — 4.13절).
    Result<void> FinishRuntimeData() noexcept;
    Result<void> AppendStateName(uint16 stateIndex) noexcept;
    // 상태·전환의 condition·consideration 목록과 복사 묶음의 함수를 배치한다.
    Result<void> LayoutEvaluationScopes() noexcept;
    Result<void> LayoutFunctionScopes() noexcept;
    // 노드 범위의 평가 범위 instance를 배치하고 요구(크기·정렬)를 돌려준다.
    Result<void> LayoutEvaluationScope(uint16 begin, uint8 count, uint32& size,
                                       uint32& alignment) noexcept;

    CompletionMask MakeCompletionMask(uint32 startBit, const CompletionTasks& tasks,
                                      const DiagnosticPlace& where) noexcept;

    // 에셋 하위 객체를 빌린다. 실패는 로그하고 그 오류다.
    template <class T>
    Result<Opened<T>> Open(ObjectHandle handle) noexcept {
        using Made = Result<Opened<T>>;
        auto borrowed = assets_.Resolve<T>(access_, handle);
        if (!borrowed) {
            LogBorrowFailure(borrowed.Error());
            return Made::Failure(borrowed.Error());
        }

        auto object = borrowed.Value().Get();
        if (!object) {
            LogBorrowFailure(object.Error());
            return Made::Failure(object.Error());
        }

        Opened<T> opened;
        opened.object = object.Value();
        opened.borrow = Move(borrowed.Value());
        return Made::Success(Move(opened));
    }

    void LogBorrowFailure(ErrorCode code) const noexcept;

    // 첫 데이터 오류를 기억한다(단계는 이어 간다).
    void Fail(ErrorCode code) noexcept {
        if (error_ == ErrorCode::None) {
            error_ = code;
        }
    }

    // 단계 끝이다: 모은 오류가 있으면 첫 오류로 실패한다.
    Result<void> EndStage() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

    // 로그에 쓸 이름들이다(할당 실패면 짧은 글자로 남는다 — 진단 전용).
    void AppendNameText(Name name, String& out) const noexcept;
    // 실행 데이터(노드 이름)용이다: 이름을 읽지 못하거나 할당이 실패하면 그 오류다.
    Result<void> AppendNodeName(Name name, String& out) const noexcept;
    String ObjectLabel(ObjectHandle handle, StringView unnamed) const noexcept;
    String FunctionLabel(const FunctionBuild& build) const noexcept;
    String AssetLabel(ObjectHandle asset) const noexcept;
    String StateLabel(ObjectHandle handle, const StateTreeState& state) const noexcept;
    String StateLabel(uint16 stateIndex) const noexcept;
    String StateWhere(ObjectHandle handle, const StateTreeState& state) const noexcept;
    // id의 상태 이름이다(없으면 id 글자).
    String StateIdLabel(const Guid& id) const noexcept;
    String TargetLabel(const StateTreeStateLink& link) const noexcept;
    // `state (이름) transition (객체 이름)`이다(owner 상태는 전환 번호로 찾는다).
    String TransitionLabel(uint16 transitionIndex) const noexcept;
    String WhereText(const DiagnosticPlace& where) const noexcept;
    void ReportUnsupported(StringView where, StringView value) noexcept;

    StringView NodeNameView(uint16 nodeIndex) const noexcept {
        return TextView(nodeTexts_[nodeIndex]);
    }

    StringView ContextDataNameView(uint16 index) const noexcept {
        return TextView(contextDataTexts_[index]);
    }

    StringView TextView(const NodeText& text) const noexcept {
        return StringView(template_->text_.Data() + text.begin, text.size);
    }

    StringView AssetName() const noexcept {
        return template_->AssetName();
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    StateTreeBuildContext context_;
    SharedPtr<StateTreeTemplate> owned_;
    StateTreeTemplate* template_ = nullptr;
    Opened<StateTree> tree_;
    Opened<StateTreeSchema> schema_;
    StateTreeLinker linker_;
    // 문맥 data 이름 위치와 id 테이블이다(contextDataDescs_와 같은 번호 — 이름 view는 끝에 확정).
    Array<NodeText> contextDataTexts_;
    Array<StateTreeTemplate::IdEntry> contextDataIds_;
    // 매개변수 id 테이블이다(번호 = 상태, 전역은 NoEditorParent — 비고 id도 0인 묶음은 없다).
    Array<StateTreeTemplate::IdEntry> parameterIds_;
    // 지금 노드(또는 스키마 Link) 안 첫 연결 오류다(노드마다 비운다).
    ErrorCode linkError_ = ErrorCode::None;
    // 이어 갈 수 없는 연결 오류다(형식 열기의 NotFound·TypeMismatch 밖 실패·할당 실패 — 6.4절).
    // 노드·스키마 Link 뒤 컴파일이 이 오류로 바로 실패한다.
    ErrorCode linkFatal_ = ErrorCode::None;
    Array<StateBuild> stateBuilds_;
    HashMap<ObjectHandle, uint16> stateIndices_;
    // 쓴 노드·전환이다(두 자리 검사).
    HashSet<ObjectHandle> usedObjects_;
    Array<NodeText> nodeTexts_;
    Array<ObjectHandle> transitionHandles_;
    // 노드 자리 종류다(nodes_와 같은 번호 — CreateNode가 nodeRole_·nodeState_로 채운다).
    Array<NodeBuild> nodeBuilds_;
    NodeRole nodeRole_ = NodeRole::Evaluator;
    uint16 nodeState_ = NoEditorParent;
    ErrorCode error_ = ErrorCode::None;
    uint32 globalCompletionEndBit_ = 0;
    uint16 evaluationSlotCount_ = 0;
    Array<FunctionBuild> functionBuilds_;
    // functionBuilds_의 id 순 번호와 (주인 id, 에셋 순) 순 연결이다.
    Array<StateTreeTemplate::IdEntry> functionIds_;
    Array<FunctionLink> functionLinks_;
};

} // namespace rocks
