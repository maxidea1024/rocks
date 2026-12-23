#include "StateTreeBindingCompiler.h"
#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Core/Guid.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/TypeLease.h>
#include <StateTree/StateTree.generated.h>
#include <StateTree/StateTreeCompiler.h>
#include <StateTree/StateTreeEventSource.h>
#include <StateTree/StateTreeSchema.generated.h>
#include <StateTree/StateTreeState.generated.h>

// StateTree 컴파일의 순서·상태 번호·id 표다(UE FStateTreeCompiler::CompileInternalImpl·CreateStates
// — Docs/Design/StateTree 3.7절 1·8). 노드·task·condition은 StateTreeCompilerNodes.cpp, 전환은
// StateTreeCompilerTransitions.cpp가 만든다.
namespace rocks {

namespace {

constexpr StringView StateTreeUnnamedAssetLabel = "(unnamed state tree)";
constexpr StringView StateTreeUnnamedStateLabel = "(unnamed state)";
constexpr StringView StateTreeUnnamedTransitionLabel = "(unnamed transition)";
constexpr StringView StateTreeUnknownNameLabel = "(unknown name)";
// 전역 매개변수 id 진단의 주인 이름이다.
constexpr StringView StateTreeGlobalParametersOwner = "global";

StringView StateTreeTransitionTypeName(StateTreeTransitionType type) noexcept {
    switch (type) {
    case StateTreeTransitionType::None:
        return "None";
    case StateTreeTransitionType::Succeeded:
        return "Succeeded";
    case StateTreeTransitionType::Failed:
        return "Failed";
    case StateTreeTransitionType::GotoState:
        return "GotoState";
    case StateTreeTransitionType::Parent:
        return "Parent";
    case StateTreeTransitionType::NextState:
        return "NextState";
    case StateTreeTransitionType::NextSelectableState:
        return "NextSelectableState";
    case StateTreeTransitionType::NextParent:
        return "NextParent";
    case StateTreeTransitionType::NextSelectableParent:
        return "NextSelectableParent";
    }

    return "Unknown";
}

// 받지 않는 상태 종류의 이름이다(받는 종류는 빈 글자).
StringView StateTreeUnsupportedStateType(StateTreeStateType type) noexcept {
    switch (type) {
    case StateTreeStateType::State:
    case StateTreeStateType::Group:
    case StateTreeStateType::Linked:
    case StateTreeStateType::LinkedAsset:
    case StateTreeStateType::Subtree:
        return StringView();
    }

    return "an unknown state type";
}

// 받지 않는 선택 방식의 이름이다(받는 방식은 빈 글자).
StringView StateTreeUnsupportedSelection(StateTreeStateSelectionBehavior behavior) noexcept {
    switch (behavior) {
    case StateTreeStateSelectionBehavior::None:
    case StateTreeStateSelectionBehavior::TryEnterState:
    case StateTreeStateSelectionBehavior::TrySelectChildrenInOrder:
    case StateTreeStateSelectionBehavior::TrySelectChildrenAtRandom:
    case StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility:
    case StateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility:
    case StateTreeStateSelectionBehavior::TryFollowTransitions:
        return StringView();
    }

    return "an unknown selection behavior";
}

// id 순(같은 id는 번호 순)으로 줄 세운다 — 겹친 id 진단이 번호 순으로 결정된다.
void SortStateTreeIds(Array<StateTreeTemplate::IdEntry>& table) noexcept {
    table.Sort([](const StateTreeTemplate::IdEntry& left,
                  const StateTreeTemplate::IdEntry& right) noexcept {
        return left.id == right.id ? left.index < right.index : GuidLess(left.id, right.id);
    });
}

// id 순 테이블에서 id를 찾는다(없으면 nullptr).
const StateTreeTemplate::IdEntry* FindStateTreeId(Span<const StateTreeTemplate::IdEntry> table,
                                                  const Guid& id) noexcept {
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(table[middle].id, id)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < table.Size() && table[low].id == id ? &table[low] : nullptr;
}

} // namespace

StateTreeCompiler::StateTreeCompiler(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     Allocator& allocator) noexcept
    : assets_(assets), access_(access), allocator_(allocator), context_(assets, access, allocator),
      linker_(*this), contextDataTexts_(allocator), contextDataIds_(allocator),
      parameterIds_(allocator), stateBuilds_(allocator), stateIndices_(allocator),
      usedObjects_(allocator), nodeTexts_(allocator), transitionHandles_(allocator),
      nodeBuilds_(allocator), functionBuilds_(allocator), functionIds_(allocator),
      functionLinks_(allocator) {
    context_.compiler_ = this;
    context_.linker_ = &linker_;
}

Result<SharedPtr<const StateTreeTemplate>> StateTreeCompiler::Compile(ObjectHandle tree) noexcept {
    using Built = Result<SharedPtr<const StateTreeTemplate>>;
    if (tree.IsNull()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) can't be compiled: the asset is null",
                   "None");
        return Built::Failure(ErrorCode::InvalidArgument);
    }

    // template을 먼저 만든다 — 실패하면 만든 실행 노드·기본값이 함께 소멸한다(3.7절 9).
    auto made = SharedPtr<StateTreeTemplate>::TryMake(allocator_, allocator_);
    if (!made) {
        return Built::Failure(made.Error());
    }

    owned_ = Move(made.Value());
    template_ = owned_.Get();
    template_->asset_ = tree;
    template_->assetName_ = AssetLabel(tree);
    context_.treeName_ = AssetName();
    context_.needsTagDictionary_ = false;
    context_.needsObjectAccess_ = false;
    context_.objectServices_ = &template_->objectServices_;

    auto opened = Open<StateTree>(tree);
    if (!opened) {
        return Built::Failure(opened.Error());
    }

    tree_ = Move(opened.Value());
    context_.bindings_ = tree_.object->bindings.View();
    auto schema = OpenSchema();
    if (!schema) {
        return Built::Failure(schema.Error());
    }

    template_->completionGlobalTasksControl_ =
        CompletionControl(tree_.object->globalTasksCompletion);

    // 순서는 UE CompileInternalImpl 그대로다(SRD19). 스키마 Link는 UE UStateTree::Link처럼 모든
    // 노드 뒤다(6.4절).
    using Stage = Result<void> (StateTreeCompiler::*)() noexcept;
    constexpr Stage Stages[] = {
        &StateTreeCompiler::CreateContextData,
        &StateTreeCompiler::CreateGlobalParameters,
        &StateTreeCompiler::CreateStates,
        &StateTreeCompiler::CreateEvaluators,
        &StateTreeCompiler::CreateGlobalTasks,
        &StateTreeCompiler::CreateStateTasksAndParameters,
        &StateTreeCompiler::CreateStateTransitions,
        &StateTreeCompiler::CreateStateConsiderations,
        &StateTreeCompiler::CreatePropertyFunctions,
        &StateTreeCompiler::LinkSchema,
    };
    for (const Stage stage : Stages) {
        auto created = (this->*stage)();
        if (!created) {
            return Built::Failure(created.Error());
        }
    }

    CheckIds();
    auto checked = EndStage();
    if (!checked) {
        return Built::Failure(checked.Error());
    }

    // 8a단계: property binding(7.4–7.7절 — id 테이블로 소스·대상을 찾으므로 id 검사 뒤다).
    StateTreeBindingCompiler bindings(*this);
    auto bound = bindings.Compile();
    if (!bound) {
        return Built::Failure(bound.Error());
    }

    auto finished = FinishRuntimeData();
    if (!finished) {
        return Built::Failure(finished.Error());
    }

    FinishNodeNames();
    template_ = nullptr;
    return Built::Success(SharedPtr<const StateTreeTemplate>(Move(owned_)));
}

Result<void> StateTreeCompiler::CreateStates() noexcept {
    const Span<const ObjectHandle> roots = tree_.object->subTrees.View();
    for (const ObjectHandle handle : roots) {
        if (handle.IsNull()) {
            Log::Warning(LogStateTree, "State Tree ({Asset}) has a missing root state",
                         AssetName());
            continue;
        }

        auto opened = Open<StateTreeState>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        // Subtree 종류는 둘째 차례가 본다(UE CreateStates 첫 loop).
        if (opened.Value().object->type == StateTreeStateType::Subtree) {
            continue;
        }

        auto created = CreateState(handle, Move(opened.Value()), NoEditorParent,
                                   StateTreeStateHandle::Invalid(), 0);
        if (!created) {
            return created;
        }
    }

    // 첫 차례 Error면 둘째 차례로 가지 않는다(3.7절 1).
    auto first = EndStage();
    if (!first) {
        return first;
    }

    auto subtrees = CreateSubtrees();
    if (!subtrees) {
        return subtrees;
    }

    auto second = EndStage();
    if (!second) {
        return second;
    }

    if (template_->frames_.IsEmpty()) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has no root state", AssetName());
        Fail(ErrorCode::InvalidArgument);
        return EndStage();
    }

    auto ids = BuildStateIds();
    if (!ids) {
        return ids;
    }

    auto linked = LinkStates();
    if (!linked) {
        return linked;
    }

    return EndStage();
}

Result<void> StateTreeCompiler::CreateState(ObjectHandle handle, Opened<StateTreeState> source,
                                            uint16 editorParent, StateTreeStateHandle parent,
                                            uint32 depth) noexcept {
    const StateTreeState& state = *source.object;
    const usize index = template_->states_.Size();
    // 번호가 특별 handle 값(0xFFFC–0xFFFF)에 닿지 않게 한다(SRD21). 이어 갈 번호가 없으므로 바로
    // 멈춘다.
    if (index >= StateTreeMaxStates) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} states", AssetName(),
                   StateTreeMaxStates);
        Fail(ErrorCode::CapacityExceeded);
        return EndStage();
    }

    const uint16 number = static_cast<uint16>(index);
    auto inserted = stateIndices_.Insert(handle, number);
    if (!inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    if (inserted.Value() == InsertOutcome::AlreadyPresent) {
        Log::Error(LogStateTree, "State Tree ({Asset}) state ({State}) is reached twice",
                   AssetName(), StateLabel(handle, state).View());
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 깊은 상태의 자식은 보지 않는다(C++ 재귀 깊이도 이 값으로 묶인다).
    if (depth >= StateTreeMaxActiveStates) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}) exceeds the maximum depth of execution "
                   "({Limit})",
                   AssetName(), StateLabel(handle, state).View(), StateTreeMaxActiveStates);
        Fail(ErrorCode::CapacityExceeded);
        return Result<void>::Success();
    }

    CheckStateSupported(handle, state);
    CheckStateAllowed(handle, state);

    // 부모 없는 상태가 frame을 연다.
    uint16 frame = 0;
    if (parent.IsValid()) {
        frame = stateBuilds_[parent.index].frame;
    } else {
        frame = static_cast<uint16>(template_->frames_.Size());
        StateTreeCompactFrame compactFrame;
        compactFrame.rootState = StateTreeStateHandle{number};
        auto pushedFrame = template_->frames_.TryPushBack(compactFrame);
        if (!pushedFrame) {
            return pushedFrame;
        }
    }

    StateTreeCompactState compact;
    compact.name = state.name;
    compact.tag = state.tag;
    compact.parent = parent;
    compact.depth = static_cast<uint8>(depth);
    compact.type = state.type;
    const bool linked = StateTreeIsLinkedType(state.type);
    compact.selectionBehavior =
        linked ? StateTreeStateSelectionBehavior::TryEnterState : state.selectionBehavior;
    compact.completionTasksControl = CompletionControl(state.tasksCompletion);
    compact.enabled = state.enabled;
    compact.checkPrerequisitesWhenActivatingChildDirectly =
        state.checkPrerequisitesWhenActivatingChildDirectly;
    auto pushedState = template_->states_.TryPushBack(Move(compact));
    if (!pushedState) {
        return pushedState;
    }

    StateBuild build;
    build.handle = handle;
    build.source = Move(source);
    build.editorParent = editorParent;
    build.frame = frame;
    auto pushedBuild = stateBuilds_.TryPushBack(Move(build));
    if (!pushedBuild) {
        return pushedBuild;
    }

    template_->states_[index].childrenBegin = static_cast<uint16>(index + 1);
    if (linked) {
        // 들어가면 부른 묶음으로 내려가므로 자식을 고를 자리가 없다(UE CreateStateRecursive).
        template_->states_[index].childrenEnd = static_cast<uint16>(index + 1);
        if (!state.children.View().IsEmpty()) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}) is linked and can't have child "
                         "states, they are ignored",
                         AssetName(), StateLabel(handle, state).View());
        }

        return Result<void>::Success();
    }

    for (const ObjectHandle childHandle : state.children.View()) {
        if (childHandle.IsNull()) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}) has a missing child state",
                         AssetName(), StateLabel(handle, state).View());
            continue;
        }

        auto child = Open<StateTreeState>(childHandle);
        if (!child) {
            return Result<void>::Failure(child.Error());
        }

        // Subtree 자식은 부모의 범위에 들지 않는다 — 둘째 차례가 번호를 준다.
        if (child.Value().object->type == StateTreeStateType::Subtree) {
            continue;
        }

        auto created = CreateState(childHandle, Move(child.Value()), number,
                                   StateTreeStateHandle{number}, depth + 1);
        if (!created) {
            return created;
        }
    }

    template_->states_[index].childrenEnd = static_cast<uint16>(template_->states_.Size());
    return Result<void>::Success();
}

void StateTreeCompiler::CheckStateSupported(ObjectHandle handle,
                                            const StateTreeState& state) noexcept {
    const StringView type = StateTreeUnsupportedStateType(state.type);
    if (!type.IsEmpty()) {
        ReportUnsupported(StateWhere(handle, state).View(), type);
    }

    const StringView selection = StateTreeUnsupportedSelection(state.selectionBehavior);
    if (!StateTreeIsLinkedType(state.type) && !selection.IsEmpty()) {
        ReportUnsupported(StateWhere(handle, state).View(), selection);
    }
}

// 스키마의 상태 종류·선택 방식 제한이다(UE :914-933 — 6.2절). 둘 다 어기면 둘 다 알린다.
// Linked·LinkedAsset은 선택 방식이 TryEnterState로 고정이라 묻지 않는다.
void StateTreeCompiler::CheckStateAllowed(ObjectHandle handle,
                                          const StateTreeState& state) noexcept {
    const StateTreeSchema& schema = *schema_.object;
    if (!schema.IsStateTypeAllowed(state.type)) {
        const String label = StateLabel(handle, state);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}): The State '{StateName}' has a restricted "
                   "type for the schema.",
                   AssetName(), label.View(), label.View());
        Fail(ErrorCode::InvalidArgument);
    }

    if (!StateTreeIsLinkedType(state.type) &&
        !schema.IsStateSelectionAllowed(state.selectionBehavior)) {
        const String label = StateLabel(handle, state);
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}): The State '{StateName}' has a restricted "
                   "selection behavior for the schema.",
                   AssetName(), label.View(), label.View());
        Fail(ErrorCode::InvalidArgument);
    }
}

StateTreeTaskCompletionType
StateTreeCompiler::CompletionControl(StateTreeTaskCompletionType asset) const noexcept {
    return schema_.object->AllowTasksCompletion() ? asset : StateTreeTaskCompletionType::Any;
}

// 둘째 차례다(UE CreateStates 829–846). 두 번 닿는 상태가 있으면 번호를 주기 전에 멈춘다.
Result<void> StateTreeCompiler::CreateSubtrees() noexcept {
    Array<SubtreeCandidate> subtrees(allocator_);
    auto found = FindSubtrees(subtrees);
    if (!found) {
        return found;
    }

    auto checked = EndStage();
    if (!checked) {
        return checked;
    }

    for (const SubtreeCandidate& subtree : subtrees) {
        auto opened = Open<StateTreeState>(subtree.state);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        const uint16* parent =
            subtree.parent.IsNull() ? nullptr : stateIndices_.Find(subtree.parent);
        auto created = CreateState(subtree.state, Move(opened.Value()),
                                   parent != nullptr ? *parent : NoEditorParent,
                                   StateTreeStateHandle::Invalid(), 0);
        if (!created) {
            return created;
        }
    }

    // 활성 경로에 같은 Subtree는 한 번만 들 수 있다.
    bool hasLinked = false;
    bool hasLinkedAsset = false;
    for (const StateTreeCompactState& state : template_->states_.View()) {
        hasLinked = hasLinked || state.type == StateTreeStateType::Linked;
        hasLinkedAsset = hasLinkedAsset || state.type == StateTreeStateType::LinkedAsset;
    }

    if (hasLinkedAsset) {
        // 부른 에셋이 무엇을 더 부르는지는 모른다.
        template_->maxActiveFrames_ = StateTreeMaxActiveFrames;
    } else if (hasLinked) {
        const usize frames = subtrees.Size() + 1;
        template_->maxActiveFrames_ = frames < StateTreeMaxActiveFrames
                                          ? static_cast<uint32>(frames)
                                          : StateTreeMaxActiveFrames;
    }

    return Result<void>::Success();
}

// 위계 전체를 stack 깊이 우선으로 돌며 Subtree 상태를 만나는 순서대로 모은다. 방문 집합이 Subtree를
// 거친 순환에서도 순회를 끝낸다.
Result<void> StateTreeCompiler::FindSubtrees(Array<SubtreeCandidate>& subtrees) noexcept {
    HashSet<ObjectHandle> visited(allocator_);
    Array<SubtreeCandidate> stack(allocator_);
    for (const ObjectHandle root : tree_.object->subTrees.View()) {
        auto pushedRoot = VisitSubtreeCandidate(SubtreeCandidate{root, {}, false}, visited, stack);
        if (!pushedRoot) {
            return pushedRoot;
        }

        while (!stack.IsEmpty()) {
            const SubtreeCandidate candidate = stack[stack.Size() - 1];
            static_cast<void>(stack.TryPopBack());
            auto opened = Open<StateTreeState>(candidate.state);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            const StateTreeState& state = *opened.Value().object;
            if (state.type == StateTreeStateType::Subtree) {
                auto added = subtrees.TryPushBack(candidate);
                if (!added) {
                    return added;
                }
            }

            // 연결 상태의 자식은 번호가 없다. 그 아래 Subtree의 편집 부모는 그 연결 상태다.
            const bool ignored = candidate.belowLinked && state.type != StateTreeStateType::Subtree;
            const ObjectHandle parent = ignored ? candidate.parent : candidate.state;
            const bool belowLinked = ignored || StateTreeIsLinkedType(state.type);
            for (const ObjectHandle child : state.children.View()) {
                auto pushedChild = VisitSubtreeCandidate(
                    SubtreeCandidate{child, parent, belowLinked}, visited, stack);
                if (!pushedChild) {
                    return pushedChild;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 처음 만난 상태만 stack에 넣는다(빈 참조는 번호를 줄 때 알린다).
Result<void> StateTreeCompiler::VisitSubtreeCandidate(const SubtreeCandidate& candidate,
                                                      HashSet<ObjectHandle>& visited,
                                                      Array<SubtreeCandidate>& stack) noexcept {
    const ObjectHandle handle = candidate.state;
    if (handle.IsNull()) {
        return Result<void>::Success();
    }

    auto added = visited.Add(handle);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() == InsertOutcome::AlreadyPresent) {
        auto opened = Open<StateTreeState>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        Log::Error(LogStateTree, "State Tree ({Asset}) state ({State}) is reached twice",
                   AssetName(), StateLabel(handle, *opened.Value().object).View());
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    return stack.TryPushBack(candidate);
}

Result<void> StateTreeCompiler::LinkStates() noexcept {
    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        const StateTreeStateType type = template_->states_[index].type;
        if (type == StateTreeStateType::Linked) {
            LinkState(static_cast<uint16>(index));
        } else if (type == StateTreeStateType::LinkedAsset) {
            if (auto linked = LinkAsset(static_cast<uint16>(index)); !linked) {
                return linked;
            }
        }
    }

    return Result<void>::Success();
}

void StateTreeCompiler::LinkState(uint16 stateIndex) noexcept {
    const Guid id = stateBuilds_[stateIndex].source.object->linkedSubtree;
    const StateTreeStateHandle target =
        id == Guid{} ? StateTreeStateHandle::Invalid() : template_->FindState(id);
    if (!target.IsValid()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}): Failed to resolve linked subtree "
                   "'{Target}'",
                   AssetName(), StateLabel(stateIndex).View(), StateIdLabel(id).View());
        Fail(ErrorCode::InvalidArgument);
        return;
    }

    // 자기 자신부터 편집 부모로 올라간다(UE :1503).
    for (uint16 parent = stateIndex; parent != NoEditorParent;
         parent = stateBuilds_[parent].editorParent) {
        if (parent == target.index) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state ({State}) is linked to its parent subtree "
                       "'{Target}', which would create an infinite loop",
                       AssetName(), StateLabel(stateIndex).View(), StateIdLabel(id).View());
            Fail(ErrorCode::InvalidArgument);
            return;
        }
    }

    if (template_->states_[target.index].type != StateTreeStateType::Subtree) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}) is linked to '{Target}', which is not a "
                   "subtree",
                   AssetName(), StateLabel(stateIndex).View(), StateIdLabel(id).View());
        Fail(ErrorCode::InvalidArgument);
        return;
    }

    template_->states_[stateIndex].linkedState = target;
}

Result<void> StateTreeCompiler::LinkAsset(uint16 stateIndex) noexcept {
    const StateTreeState& state = *stateBuilds_[stateIndex].source.object;
    const ObjectHandle target = state.linkedAsset.Handle();
    const bool tagged = state.tag.id != Guid{};
    const bool bound = AreParametersBound(state);
    // 매개변수의 binding은 이 상태가 부르는 에셋의 배치로 컴파일된다.
    template_->states_[stateIndex].canOverrideLinkedAsset = tagged && !bound;
    if (target.IsNull()) {
        if (!tagged) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}) has no linked asset and no tag to "
                         "override it, it can never be entered",
                         AssetName(), StateLabel(stateIndex).View());
        } else if (bound) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) state ({State}) has no linked asset and can't be "
                         "overridden because its parameters have bindings, it can never be entered",
                         AssetName(), StateLabel(stateIndex).View());
        }

        return Result<void>::Success();
    }

    auto added = AddLinkedAsset(target, DiagnosticPlace{stateIndex, {}, {}});
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    template_->states_[stateIndex].linkedAssetIndex = added.Value();
    return Result<void>::Success();
}

Result<StateTreeIndex16> StateTreeCompiler::AddLinkedAsset(ObjectHandle target,
                                                           const DiagnosticPlace& where) noexcept {
    using Added = Result<StateTreeIndex16>;
    if (target == template_->asset_) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where} is linked to its own asset, which would create an "
                   "infinite loop",
                   AssetName(), WhereText(where).View());
        Fail(ErrorCode::InvalidArgument);
        return Added::Success(StateTreeIndex16{});
    }

    auto opened = Open<StateTree>(target);
    if (!opened) {
        return Added::Failure(opened.Error());
    }

    const ObjectHandle schemaHandle = opened.Value().object->schema.Handle();
    if (schemaHandle.IsNull()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: linked asset '{Target}' has no schema",
                   AssetName(), WhereText(where).View(), AssetLabel(target).View());
        Fail(ErrorCode::InvalidArgument);
        return Added::Success(StateTreeIndex16{});
    }

    auto schema = Open<StateTreeSchema>(schemaHandle);
    if (!schema) {
        return Added::Failure(schema.Error());
    }

    const TypeLease targetSchema = schema.Value().object->GetType();
    if (targetSchema.Id() != template_->schemaType_) {
        const TypeLease ownSchema = schema_.object->GetType();
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: linked asset '{Target}' has schema "
                   "{TargetSchema}, expected {Schema}",
                   AssetName(), WhereText(where).View(), AssetLabel(target).View(),
                   targetSchema.Name(), ownSchema.Name());
        Fail(ErrorCode::TypeMismatch);
        return Added::Success(StateTreeIndex16{});
    }

    Array<ObjectHandle>& assets = template_->linkedAssets_;
    usize index = 0;
    while (index < assets.Size() && assets[index] != target) {
        ++index;
    }

    if (index == assets.Size()) {
        if (auto pushed = assets.TryPushBack(target); !pushed) {
            return Added::Failure(pushed.Error());
        }
    }

    return Added::Success(StateTreeIndex16{static_cast<uint16>(index)});
}

bool StateTreeCompiler::AreParametersBound(const StateTreeState& state) const noexcept {
    if (state.parametersId == Guid{}) {
        return false;
    }

    for (const StateTreePropertyBinding& binding : tree_.object->bindings.View()) {
        if (binding.source.structId == state.parametersId ||
            binding.target.structId == state.parametersId) {
            return true;
        }
    }

    return false;
}

// 상태 id 표다. 전환 대상 풀기(GotoState)가 쓰므로 상태 단계 끝에 만든다. 빈 값·중복 진단은
// 8단계다.
Result<void> StateTreeCompiler::BuildStateIds() noexcept {
    Array<StateTreeTemplate::IdEntry>& table = template_->stateIds_;
    auto reserved = table.TryReserve(stateBuilds_.Size());
    if (!reserved) {
        return reserved;
    }

    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        auto pushed = table.TryPushBack(StateTreeTemplate::IdEntry{
            stateBuilds_[index].source.object->id, static_cast<uint16>(index)});
        if (!pushed) {
            return pushed;
        }
    }

    SortStateTreeIds(table);
    return Result<void>::Success();
}

// id는 종류 사이에서도 겹치지 않는다(binding 소스 id — 6.3절). 종류 순서 상태 → 노드 → 전환 →
// 문맥 data → 매개변수로 보고, 앞 종류에 이미 있는 id는 뒤 종류 쪽 이름으로 알린다. 노드가 되지
// 않은 property function은 그 뒤에 본다.
void StateTreeCompiler::CheckIds() noexcept {
    SortStateTreeIds(template_->nodeIds_);
    SortStateTreeIds(template_->transitionIds_);
    SortStateTreeIds(contextDataIds_);
    SortStateTreeIds(parameterIds_);
    const Span<const StateTreeTemplate::IdEntry> tables[] = {
        template_->stateIds_.View(), template_->nodeIds_.View(), template_->transitionIds_.View(),
        contextDataIds_.View(), parameterIds_.View()};
    const auto check = [this, &tables](usize kindIndex, StringView kind, auto&& label) noexcept {
        const Span<const StateTreeTemplate::IdEntry> table = tables[kindIndex];
        for (usize at = 0; at < table.Size(); ++at) {
            const StateTreeTemplate::IdEntry& entry = table[at];
            bool usedBefore = at > 0 && table[at - 1].id == entry.id;
            for (usize earlier = 0; earlier < kindIndex && !usedBefore; ++earlier) {
                usedBefore = FindStateTreeId(tables[earlier], entry.id) != nullptr;
            }

            if (entry.id == Guid{}) {
                const String name = label(entry.index);
                Log::Error(LogStateTree, "State Tree ({Asset}) {Kind} ({Name}) has an empty id",
                           AssetName(), kind, name.View());
                Fail(ErrorCode::InvalidArgument);
            } else if (usedBefore) {
                const String name = label(entry.index);
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice",
                           AssetName(), kind, name.View(), entry.id);
                Fail(ErrorCode::InvalidArgument);
            }
        }
    };

    check(0, "state", [this](uint16 index) noexcept { return StateLabel(index); });
    check(1, "node", [this](uint16 index) noexcept {
        String name(allocator_);
        static_cast<void>(name.TryAppend(NodeNameView(index)));
        return name;
    });
    check(2, "transition", [this](uint16 index) noexcept {
        return ObjectLabel(transitionHandles_[index], StateTreeUnnamedTransitionLabel);
    });
    check(3, "context data", [this](uint16 index) noexcept {
        String name(allocator_);
        static_cast<void>(name.TryAppend(ContextDataNameView(index)));
        return name;
    });
    check(4, "parameters", [this](uint16 index) noexcept {
        if (index != NoEditorParent) {
            return StateLabel(index);
        }

        String name(allocator_);
        static_cast<void>(name.TryAppend(StateTreeGlobalParametersOwner));
        return name;
    });

    // 만든 함수는 위에서 노드로 보았다.
    for (const FunctionBuild& build : functionBuilds_.View()) {
        if (!build.created) {
            CheckSourceId(build.source.object->id, "property function", FunctionLabel(build));
        }
    }

    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        if (template_->states_[index].hasRequiredEvent) {
            CheckSourceId(StateTreeEventSourceId(stateBuilds_[index].source.object->id),
                          "state event", StateLabel(static_cast<uint16>(index)));
        }
    }

    for (const StateTreeTemplate::IdEntry& entry : template_->transitionIds_.View()) {
        if (template_->transitions_[entry.index].trigger == StateTreeTransitionTrigger::OnEvent) {
            CheckSourceId(
                StateTreeEventSourceId(entry.id), "transition event",
                ObjectLabel(transitionHandles_[entry.index], StateTreeUnnamedTransitionLabel));
        }
    }
}

// 상태 event와 전환 event의 소스 id가 같으면 두 owner id도 같다 — 위 검사가 이미 알렸다.
void StateTreeCompiler::CheckSourceId(const Guid& id, StringView kind,
                                      const String& name) noexcept {
    const Span<const StateTreeTemplate::IdEntry> tables[] = {
        template_->stateIds_.View(), template_->nodeIds_.View(), template_->transitionIds_.View(),
        contextDataIds_.View(), parameterIds_.View()};
    for (const Span<const StateTreeTemplate::IdEntry>& table : tables) {
        if (FindStateTreeId(table, id) != nullptr) {
            Log::Error(LogStateTree, "State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice",
                       AssetName(), kind, name.View(), id);
            Fail(ErrorCode::InvalidArgument);
            return;
        }
    }
}

const StateTreeTemplate::IdEntry* StateTreeCompiler::FindParameters(const Guid& id) const noexcept {
    return FindStateTreeId(parameterIds_.View(), id);
}

// text_가 더 자라지 않는 지금 노드·문맥 data 이름 view를 확정한다.
void StateTreeCompiler::FinishNodeNames() noexcept {
    for (usize index = 0; index < template_->nodes_.Size(); ++index) {
        template_->nodes_[index]->nodeName_ = NodeNameView(static_cast<uint16>(index));
    }

    for (usize index = 0; index < template_->contextDataDescs_.Size(); ++index) {
        template_->contextDataDescs_[index].name = ContextDataNameView(static_cast<uint16>(index));
    }
}

void StateTreeCompiler::LogBorrowFailure(ErrorCode code) const noexcept {
    Log::Error(LogStateTree, "State Tree ({Asset}) object can't be borrowed ({Code})", AssetName(),
               ErrorCodeName(code));
}

void StateTreeCompiler::ReportUnsupported(StringView where, StringView value) noexcept {
    Log::Error(LogStateTree,
               "State Tree ({Asset}) {Where} uses {Value}, which is not supported yet", AssetName(),
               where, value);
    Fail(ErrorCode::Unsupported);
}

void StateTreeCompiler::AppendNameText(Name name, String& out) const noexcept {
    NamePool* names = assets_.Names();
    if (names != nullptr) {
        auto lease = names->Acquire(name);
        if (lease) {
            static_cast<void>(out.TryAppend(lease.Value().View()));
            return;
        }
    }

    static_cast<void>(out.TryAppend(StateTreeUnknownNameLabel));
}

Result<void> StateTreeCompiler::AppendNodeName(Name name, String& out) const noexcept {
    NamePool* names = assets_.Names();
    if (names == nullptr) {
        Log::Error(LogStateTree, "State Tree ({Asset}) node name can't be read: no name pool",
                   AssetName());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = names->Acquire(name);
    if (!lease) {
        Log::Error(LogStateTree, "State Tree ({Asset}) node name can't be read ({Code})",
                   AssetName(), ErrorCodeName(lease.Error()));
        return Result<void>::Failure(lease.Error());
    }

    auto appended = out.TryAppend(lease.Value().View());
    if (!appended) {
        return Result<void>::Failure(appended.Error());
    }

    return Result<void>::Success();
}

String StateTreeCompiler::ObjectLabel(ObjectHandle handle, StringView unnamed) const noexcept {
    String label(allocator_);
    auto named = assets_.GetName(access_, handle, label);
    if (!named || label.ByteCount() == 0) {
        static_cast<void>(label.TryAssign(unnamed));
    }

    return label;
}

String StateTreeCompiler::AssetLabel(ObjectHandle asset) const noexcept {
    return ObjectLabel(asset, StateTreeUnnamedAssetLabel);
}

String StateTreeCompiler::StateLabel(ObjectHandle handle,
                                     const StateTreeState& state) const noexcept {
    if (state.name.IsNone()) {
        return ObjectLabel(handle, StateTreeUnnamedStateLabel);
    }

    String label(allocator_);
    AppendNameText(state.name, label);
    return label;
}

String StateTreeCompiler::StateLabel(uint16 stateIndex) const noexcept {
    const StateBuild& build = stateBuilds_[stateIndex];
    return StateLabel(build.handle, *build.source.object);
}

// 오류 자리 글자 `state (이름)`이다.
String StateTreeCompiler::StateWhere(ObjectHandle handle,
                                     const StateTreeState& state) const noexcept {
    String where(allocator_);
    static_cast<void>(where.TryAppend("state ("));
    static_cast<void>(where.TryAppend(StateLabel(handle, state).View()));
    static_cast<void>(where.TryAppend(")"));
    return where;
}

// 진단 자리 글자다: `node (이름)`·`global tasks`·`state (이름)`·`state (이름) transition (객체
// 이름)`.
String StateTreeCompiler::WhereText(const DiagnosticPlace& where) const noexcept {
    if (!where.node.IsEmpty()) {
        String text(allocator_);
        static_cast<void>(text.TryAppend("node ("));
        static_cast<void>(text.TryAppend(where.node));
        static_cast<void>(text.TryAppend(")"));
        return text;
    }

    if (where.state == NoEditorParent) {
        String text(allocator_);
        static_cast<void>(text.TryAppend("global tasks"));
        return text;
    }

    const StateBuild& build = stateBuilds_[where.state];
    String text = StateWhere(build.handle, *build.source.object);
    if (!where.transition.IsNull()) {
        static_cast<void>(text.TryAppend(" transition ("));
        static_cast<void>(
            text.TryAppend(ObjectLabel(where.transition, StateTreeUnnamedTransitionLabel).View()));
        static_cast<void>(text.TryAppend(")"));
    }

    return text;
}

String StateTreeCompiler::TransitionLabel(uint16 transitionIndex) const noexcept {
    // 상태의 전환은 표에 이어져 있다.
    uint16 owner = NoEditorParent;
    for (usize index = 0; index < template_->states_.Size(); ++index) {
        const StateTreeCompactState& state = template_->states_[index];
        if (transitionIndex >= state.transitionsBegin &&
            transitionIndex - state.transitionsBegin < state.transitionsNum) {
            owner = static_cast<uint16>(index);
            break;
        }
    }

    return WhereText(DiagnosticPlace{owner, transitionHandles_[transitionIndex], {}});
}

// 전환 대상 글자다: GotoState는 대상 상태 이름(못 찾으면 id), 나머지는 종류 이름.
String StateTreeCompiler::TargetLabel(const StateTreeStateLink& link) const noexcept {
    if (link.linkType == StateTreeTransitionType::GotoState) {
        return StateIdLabel(link.id);
    }

    String label(allocator_);
    static_cast<void>(label.TryAppend(StateTreeTransitionTypeName(link.linkType)));
    return label;
}

String StateTreeCompiler::StateIdLabel(const Guid& id) const noexcept {
    const StateTreeStateHandle target = template_->FindState(id);
    if (target.IsValid() && id != Guid{}) {
        return StateLabel(target.index);
    }

    auto text = TryFormat(allocator_, "{}", id);
    return text ? Move(text.Value()) : String(allocator_);
}

Result<SharedPtr<const StateTreeTemplate>> BuildStateTreeTemplate(ObjectRegistry& assets,
                                                                  const ObjectAccessContext& access,
                                                                  ObjectHandle tree,
                                                                  Allocator& allocator) noexcept {
    StateTreeCompiler compiler(assets, access, allocator);
    return compiler.Compile(tree);
}

} // namespace rocks
