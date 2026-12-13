#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphMutatorModel.h>

namespace rocks::editor {

namespace {

// mutator 호출의 source다(모델이 혼자 쓴다).
constexpr uint64 GraphViewSource = 1;

// mutator 적용 실패를 결과로 바꾼다(명령 검증·고장은 거부, 그 밖은 실패 — GraphCommands와 같다).
GraphEditResult ExecuteFailure(ErrorCode error,
                               const nodegraph::GraphCommandFailure& failure) noexcept {
    GraphEditResult result;
    result.error = error;
    if (error == ErrorCode::InvalidArgument || error == ErrorCode::DependencyFailed) {
        result.status = CommandStatus::Rejected;
        result.issue = CommandIssue::DocumentRule;
        result.failure = failure;
    } else if (error == ErrorCode::Busy) {
        result.status = CommandStatus::Rejected;
        result.issue = CommandIssue::Busy;
    } else {
        result.status = CommandStatus::Failed;
    }

    return result;
}

bool TouchesDomain(Span<const nodegraph::NodeTypeKey> keys, Name domain) noexcept {
    for (const nodegraph::NodeTypeKey& key : keys) {
        if (key.domain == domain) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<SharedPtr<GraphMutatorModel>>
GraphMutatorModel::TryMake(Allocator& allocator, nodegraph::GraphDocument& document,
                           nodegraph::GraphDocumentLayout& layout,
                           nodegraph::NodeTypeRegistry& registry,
                           nodegraph::GraphIdSource& ids) noexcept {
    auto made = SharedPtr<GraphMutatorModel>::TryMake(allocator, allocator, document, layout,
                                                      registry, ids);
    if (!made) {
        return made;
    }

    if (auto started = made.Value()->Start(); !started) {
        return Result<SharedPtr<GraphMutatorModel>>::Failure(started.Error());
    }

    return made;
}

GraphMutatorModel::GraphMutatorModel(Allocator& allocator, nodegraph::GraphDocument& document,
                                     nodegraph::GraphDocumentLayout& layout,
                                     nodegraph::NodeTypeRegistry& registry,
                                     nodegraph::GraphIdSource& ids) noexcept
    : GraphViewModel(allocator), document_(document), layout_(layout), registry_(registry),
      ids_(ids), patches_(allocator) {
}

GraphMutatorModel::~GraphMutatorModel() noexcept {
    if (mutator_.Get() != nullptr && mutator_->InteractionOpen()) {
        ++applying_;
        auto cancelled = mutator_->CancelInteraction(GraphViewSource);
        --applying_;
        if (!cancelled) {
            Log::Error(LogGraphView,
                       "A graph model was destroyed with an open interaction that could not be "
                       "cancelled ({Error}); the document keeps its interactive changes",
                       ErrorCodeName(cancelled.Error()));
        }
    }

    if (watching_) {
        registry_.RemoveListener(*this);
    }

    if (listening_) {
        mutator_->RemoveListener(*this);
    }
}

Result<void> GraphMutatorModel::Start() noexcept {
    auto made = UniquePtr<nodegraph::GraphMutator>::TryMake(allocator_, document_, layout_,
                                                            registry_, ids_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    mutator_ = Move(made.Value());
    if (auto initialized = mutator_->Initialize(); !initialized) {
        return initialized;
    }

    // 옛 버전 노드를 옮긴다(기록 없는 변경 — 10.1절, 세션과 같다).
    nodegraph::GraphMigrationReport report(allocator_);
    if (auto migrated = mutator_->Migrate(GraphViewSource, report); !migrated) {
        return migrated;
    }

    for (const nodegraph::GraphMigrationEntry& entry : report.entries) {
        if (entry.failure != nodegraph::GraphCommandReason::None) {
            Log::Warning(LogGraphView,
                         "A graph node could not migrate to its current version; it keeps its old "
                         "version");
        }
    }

    if (auto listened = mutator_->AddListener(*this); !listened) {
        return listened;
    }

    listening_ = true;
    if (auto watched = registry_.AddListener(*this); !watched) {
        return watched;
    }

    watching_ = true;
    return Result<void>::Success();
}

Result<GraphViewRead> GraphMutatorModel::Read() noexcept {
    return Result<GraphViewRead>::Success(GraphViewRead(document_, layout_, registry_));
}

bool GraphMutatorModel::CheckChange(GraphEditResult& result) const noexcept {
    if (Notifying()) {
        result = BusyResult();
        return false;
    }

    if (IsReadOnly()) {
        result = RejectedResult(CommandIssue::ReadOnly, ErrorCode::DependencyFailed);
        return false;
    }

    return true;
}

GraphEditResult GraphMutatorModel::Execute(const nodegraph::GraphCommandList& commands,
                                           const Text& title) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    // 제목은 기록부가 없어 쓰지 않는다(undo 목록에 제목 칸이 없다).
    (void)title;
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (mutator_->InteractionOpen()) {
        return BusyResult();
    }

    // 기록 자리를 먼저 잡는다(적용 뒤 기록이 실패하지 않게).
    if (auto reserved = patches_.TryReserve(applied_ + 1); !reserved) {
        return FailedResult(reserved.Error());
    }

    nodegraph::GraphCommandFailure failure;
    const uint64 epoch = BeginApply();
    auto patch = mutator_->Execute(GraphViewSource, mutator_->Revision(), commands, &failure);
    EndApply();
    if (!patch) {
        return ExecuteFailure(patch.Error(), failure);
    }

    // 적용 중 등록표가 바뀌었으면 undo 목록이 비워졌다 — 이 patch도 낡았으므로 기록하지 않는다.
    if (epoch == epoch_ && !patch.Value().IsEmpty()) {
        Record(Move(patch.Value()));
    }

    return result;
}

GraphEditResult GraphMutatorModel::BeginInteraction(const Text& title,
                                                    GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    (void)title;
    if (owner == nullptr) {
        return FailedResult(ErrorCode::InvalidArgument);
    }

    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (mutator_->InteractionOpen()) {
        return BusyResult();
    }

    (void)BeginApply();
    auto begun = mutator_->BeginInteraction(GraphViewSource);
    EndApply();
    if (!begun) {
        return ExecuteFailure(begun.Error(), {});
    }

    bracketEpoch_ = epoch_;
    owner_ = owner;
    return result;
}

GraphEditResult
GraphMutatorModel::UpdateInteraction(GraphInteractionOwner owner,
                                     const nodegraph::GraphCommandList& commands) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (!mutator_->InteractionOpen() || owner == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    // bracket 안 patch는 확정 때 합친 patch로 받는다(GraphCommands와 같다).
    nodegraph::GraphCommandFailure failure;
    (void)BeginApply();
    auto patch = mutator_->Execute(GraphViewSource, mutator_->Revision(), commands, &failure);
    EndApply();
    if (!patch) {
        return ExecuteFailure(patch.Error(), failure);
    }

    return result;
}

GraphEditResult GraphMutatorModel::CommitInteraction(GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    if (Notifying()) {
        return BusyResult();
    }

    if (InteractionOwner() == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    if (auto reserved = patches_.TryReserve(applied_ + 1); !reserved) {
        return FailedResult(reserved.Error());
    }

    (void)BeginApply();
    auto patch = mutator_->EndInteraction(GraphViewSource);
    EndApply();
    if (!patch) {
        return FailedResult(patch.Error());
    }

    owner_ = nullptr;

    if (bracketEpoch_ != epoch_) {
        Log::Warning(LogGraphView,
                     "Node types changed during a graph interaction; the committed change has no "
                     "undo step");
        return {};
    }

    if (!patch.Value().IsEmpty()) {
        Record(Move(patch.Value()));
    }

    return {};
}

GraphEditResult GraphMutatorModel::CancelInteraction(GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    if (Notifying()) {
        return BusyResult();
    }

    if (InteractionOwner() == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    (void)BeginApply();
    auto cancelled = mutator_->CancelInteraction(GraphViewSource);
    EndApply();
    if (!cancelled) {
        return FailedResult(cancelled.Error());
    }

    owner_ = nullptr;
    return {};
}

GraphInteractionOwner GraphMutatorModel::InteractionOwner() const noexcept {
    return mutator_.Get() != nullptr && mutator_->InteractionOpen() ? owner_ : nullptr;
}

GraphEditResult GraphMutatorModel::Undo() noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (mutator_->InteractionOpen()) {
        return BusyResult();
    }

    if (applied_ == 0) {
        return RejectedResult(CommandIssue::NoHistory, ErrorCode::NotFound);
    }

    const uint64 epoch = BeginApply();
    auto undone = mutator_->Undo(GraphViewSource, patches_[applied_ - 1]);
    EndApply();
    if (!undone) {
        return FailedResult(undone.Error());
    }

    if (epoch == epoch_) {
        --applied_;
    }
    return result;
}

GraphEditResult GraphMutatorModel::Redo() noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (mutator_->InteractionOpen()) {
        return BusyResult();
    }

    if (applied_ == patches_.Size()) {
        return RejectedResult(CommandIssue::NoHistory, ErrorCode::NotFound);
    }

    const uint64 epoch = BeginApply();
    auto redone = mutator_->Redo(GraphViewSource, patches_[applied_]);
    EndApply();
    if (!redone) {
        return FailedResult(redone.Error());
    }

    if (epoch == epoch_) {
        ++applied_;
    }
    return result;
}

bool GraphMutatorModel::CanUndo() const noexcept {
    return applied_ > 0 && InteractionOwner() == nullptr && !IsReadOnly();
}

bool GraphMutatorModel::CanRedo() const noexcept {
    return applied_ < patches_.Size() && InteractionOwner() == nullptr && !IsReadOnly();
}

bool GraphMutatorModel::IsReadOnly() const noexcept {
    return mutator_.Get() == nullptr || mutator_->IsBroken();
}

nodegraph::GraphIdSource* GraphMutatorModel::Ids() noexcept {
    return &ids_;
}

void GraphMutatorModel::Record(nodegraph::GraphPatch&& patch) noexcept {
    if (patches_.Size() > applied_) {
        (void)patches_.TryRemoveAt(applied_, patches_.Size() - applied_);
    }

    // 자리는 부른 쪽이 잡았으므로 실패하지 않는다.
    (void)patches_.TryPushBack(Move(patch));
    ++applied_;
}

uint64 GraphMutatorModel::BeginApply() noexcept {
    ++applying_;
    return epoch_;
}

void GraphMutatorModel::EndApply() noexcept {
    --applying_;
    if (applying_ == 0 && dropPending_) {
        dropPending_ = false;
        DropHistory();
    }

    ReportBroken();
}

void GraphMutatorModel::DropHistory() noexcept {
    if (!patches_.IsEmpty()) {
        Log::Warning(LogGraphView,
                     "Node types changed; the graph model dropped its {Count} undo step(s)",
                     patches_.Size());
    }

    patches_.Clear();
    applied_ = 0;
}

void GraphMutatorModel::ReportBroken() noexcept {
    // 미룬 등록표 반영(bracket 끝·통지 끝)의 실패는 mutator가 고장으로만 남긴다 — 처음 본 때
    // 알린다.
    if (brokenReported_ || mutator_.Get() == nullptr || !mutator_->IsBroken()) {
        return;
    }

    brokenReported_ = true;
    Log::Error(LogGraphView,
               "A graph model's mutator broke (a deferred node type refresh failed); the graph "
               "is read-only");
}

void GraphMutatorModel::OnGraphChanged(const nodegraph::GraphChangeBatch& batch) noexcept {
    NotifyChanged(batch, OwnBatch(batch, applying_ > 0));
}

void GraphMutatorModel::OnNodeTypesChanged(Span<const nodegraph::NodeTypeKey> keys) noexcept {
    if (!TouchesDomain(keys, document_.domain)) {
        return;
    }

    // 재등록은 patch를 낡게 한다 — 그 전 undo 목록을 버린다(세션의 기록부 비우기와 같다). 이 모델의
    // 호출 중이면(통지 콜백 안 등록) 그 호출이 patch를 쓰고 있으므로 호출이 끝난 뒤 버린다.
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    ++epoch_;
    if (auto refreshed = mutator_->RefreshNodeTypes(GraphViewSource, keys); !refreshed) {
        brokenReported_ = true;
        Log::Error(LogGraphView,
                   "Changed node types could not be applied to a graph model ({Error}); the graph "
                   "is read-only",
                   ErrorCodeName(refreshed.Error()));
    }

    if (applying_ > 0) {
        dropPending_ = true;
    } else {
        DropHistory();
        ReportBroken();
    }
}

} // namespace rocks::editor
