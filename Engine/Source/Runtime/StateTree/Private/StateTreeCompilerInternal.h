#pragma once

#include <Base/Guid.h>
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
#include <StateTree/StateTree.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeState.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/StateTreeTransition.h>

namespace rocks {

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
    // 편집 부모가 없는 상태(맨 위)의 editorParent 값이다.
    static constexpr uint16 NoEditorParent = StateTreeStateHandle::InvalidIndex;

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
    // 묶음, transition이 있으면 그 상태의 전환이다.
    struct DiagnosticPlace {
        uint16 state = NoEditorParent;
        ObjectHandle transition;
    };

    // 완료 묶음의 task들이다(bit i = i번째 task).
    struct CompletionTasks {
        uint32 consideredMask = 0;
        uint32 count = 0;
        uint8 enabledCount = 0;

        void Add(const StateTreeTask& task) noexcept;
    };

    // 1단계: 상태 번호(UE CreateStates·CreateStateRecursive).
    Result<void> CreateStates() noexcept;
    Result<void> CreateState(ObjectHandle handle, Opened<StateTreeState> source,
                             uint16 editorParent, StateTreeStateHandle parent,
                             uint32 depth) noexcept;
    void CheckStateSupported(ObjectHandle handle, const StateTreeState& state) noexcept;
    Result<void> CreateSubtrees() noexcept;
    Result<void> VisitSubtreeCandidate(ObjectHandle handle, HashSet<ObjectHandle>& visited,
                                       Array<ObjectHandle>& stack) noexcept;
    Result<void> BuildStateIds() noexcept;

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
    void ResolveTransitionTarget(uint16 stateIndex, const StateTreeStateLink& link,
                                 const DiagnosticPlace& where,
                                 StateTreeCompactTransition& compact) noexcept;
    uint16 NextSelectableSibling(uint16 stateIndex) const noexcept;
    uint16 EditorRoot(uint16 stateIndex) const noexcept;

    // 7단계: 노드 하나. 데이터 오류(로그·Fail 뒤)는 null 성공이다.
    Result<StateTreeRuntimeNode*> CreateNode(ObjectHandle handle, const StateTreeNode& node,
                                             StateTreeNodeKind kind,
                                             StateTreeDataHandle slot) noexcept;
    Result<StateTreeRuntimeNode*> CreateTask(ObjectHandle handle, const StateTreeTask& task,
                                             StateTreeDataHandle slot) noexcept;
    Result<void> CopyInstanceDefaults(const StateTreeNode& node, StateTreeRuntimeNode& runtime,
                                      StringView nodeName, StateTreeDataHandle slot) noexcept;
    Result<StateTreeIndex16> AddInstanceTemplate(StateTreeInstanceValue value) noexcept;

    // 8단계: id 검사와 노드 이름 확정.
    void CheckIds() noexcept;
    void FinishNodeNames() noexcept;

    // 9단계(SR1b): 상태 이름·실행 마커·평가 범위 배치(UE UpdateRuntimeFlags — 4.13절).
    Result<void> FinishRuntimeData() noexcept;
    Result<void> AppendStateName(uint16 stateIndex) noexcept;
    // condition 목록의 평가 범위 instance를 배치하고 요구(크기·정렬)를 돌려준다.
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
    String StateLabel(ObjectHandle handle, const StateTreeState& state) const noexcept;
    String StateLabel(uint16 stateIndex) const noexcept;
    String StateWhere(ObjectHandle handle, const StateTreeState& state) const noexcept;
    String TargetLabel(const StateTreeStateLink& link) const noexcept;
    String WhereText(const DiagnosticPlace& where) const noexcept;
    void ReportUnsupported(StringView where, StringView value) noexcept;

    StringView NodeNameView(uint16 nodeIndex) const noexcept {
        const NodeText& text = nodeTexts_[nodeIndex];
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
    Array<StateBuild> stateBuilds_;
    HashMap<ObjectHandle, uint16> stateIndices_;
    // 쓴 노드·전환이다(두 자리 검사).
    HashSet<ObjectHandle> usedObjects_;
    Array<NodeText> nodeTexts_;
    Array<ObjectHandle> transitionHandles_;
    ErrorCode error_ = ErrorCode::None;
    uint32 globalCompletionEndBit_ = 0;
    uint16 evaluationSlotCount_ = 0;
};

} // namespace rocks
