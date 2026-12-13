#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

namespace {

// 기록부 제목으로 푼 Text다(원문 문맥 — 기록부 제목은 다른 편집 명령처럼 원문이다). 풀지 못하면
// 원문 패턴을 쓰고 Warning을 남긴다. 값이 사는 동안 View가 유효하다.
class ResolvedTitle {
public:
    explicit ResolvedTitle(const Text& title) noexcept
        : title_(title), shown_(ResolveText(title, TextContextSnapshot::Source())) {
        if (!shown_) {
            Log::Warning(LogGraphView,
                         "A graph edit title could not be resolved ({Error}); its source pattern "
                         "is used: {Title}",
                         ErrorCodeName(shown_.Error()), title.SourcePattern());
        }
    }

    StringView View() const noexcept {
        return shown_ ? shown_.Value().value.View() : title_.SourcePattern();
    }

private:
    const Text& title_;
    Result<ResolvedText> shown_;
};

GraphEditResult FromCommand(const CommandResult& done,
                            const nodegraph::GraphCommandFailure& failure) noexcept {
    GraphEditResult result;
    result.status = done.status;
    result.issue = done.issue;
    result.error = done.error;
    if (done.status == CommandStatus::Rejected && done.issue == CommandIssue::DocumentRule) {
        result.failure = failure;
    }

    return result;
}

} // namespace

Result<SharedPtr<GraphSessionModel>>
GraphSessionModel::TryMake(Allocator& allocator, GraphEditing& graphs, GraphEditSession& session,
                           GraphCommands& commands, EditCommands& edits,
                           DocumentId document) noexcept {
    EditDocument* found = graphs.Documents().Find(document);
    if (found == nullptr) {
        return Result<SharedPtr<GraphSessionModel>>::Failure(ErrorCode::NotFound);
    }

    const AssetDocument* asset = found->AsAssetDocument();
    if (graphs.Find(session.GetAssetId(), session.GetObject()) != &session || asset == nullptr ||
        !(asset->GetAssetId() == session.GetAssetId())) {
        return Result<SharedPtr<GraphSessionModel>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<GraphSessionModel>::TryMake(allocator, allocator, graphs, session,
                                                      commands, edits, document);
    if (!made) {
        return made;
    }

    if (auto started = made.Value()->Start(); !started) {
        return Result<SharedPtr<GraphSessionModel>>::Failure(started.Error());
    }

    return made;
}

GraphSessionModel::GraphSessionModel(Allocator& allocator, GraphEditing& graphs,
                                     GraphEditSession& session, GraphCommands& commands,
                                     EditCommands& edits, DocumentId document) noexcept
    : GraphViewModel(allocator), graphs_(&graphs), session_(&session), commands_(commands),
      edits_(edits), document_(document) {
}

GraphSessionModel::~GraphSessionModel() noexcept {
    if (session_ != nullptr && BracketOpen()) {
        ++applying_;
        const CommandResult cancelled = commands_.CancelInteraction(Header(transaction_));
        --applying_;
        if (!cancelled.IsSuccess()) {
            Log::Error(LogGraphView,
                       "A graph model was destroyed with an open interaction that could not be "
                       "cancelled ({Error})",
                       ErrorCodeName(cancelled.error));
        }
    }

    Detach();
}

Result<void> GraphSessionModel::Start() noexcept {
    // 실패하면 소멸이 Detach로 뗀다(걸지 않은 구독의 제거는 아무것도 하지 않는다).
    if (auto listened = session_->AddListener(*this); !listened) {
        return listened;
    }

    return graphs_->AddListener(*this);
}

void GraphSessionModel::Detach() noexcept {
    if (session_ != nullptr) {
        session_->RemoveListener(*this);
        session_ = nullptr;
    }

    if (graphs_ != nullptr) {
        graphs_->RemoveListener(*this);
        graphs_ = nullptr;
    }

    ForgetBracket();
}

Result<GraphViewRead> GraphSessionModel::Read() noexcept {
    if (session_ == nullptr) {
        return Result<GraphViewRead>::Failure(ErrorCode::NotFound);
    }

    auto read = session_->Read();
    if (!read) {
        return Result<GraphViewRead>::Failure(read.Error());
    }

    return Result<GraphViewRead>::Success(
        GraphViewRead(Move(read.Value()), *session_->Binding().registry));
}

bool GraphSessionModel::CheckChange(GraphEditResult& result) const noexcept {
    if (Notifying()) {
        result = BusyResult();
        return false;
    }

    if (session_ == nullptr) {
        result = RejectedResult(CommandIssue::ReadOnly, ErrorCode::NotFound);
        return false;
    }

    return true;
}

bool GraphSessionModel::CheckStart(GraphEditResult& result) const noexcept {
    if (!CheckChange(result)) {
        return false;
    }

    // 고장 세션·읽기 전용 문서는 GraphCommands에 가기 전에 mutator 모델과 같은 이유로 거부한다.
    if (IsReadOnly()) {
        result = RejectedResult(CommandIssue::ReadOnly, ErrorCode::DependencyFailed);
        return false;
    }

    return true;
}

CommandHeader GraphSessionModel::Header(uint64 transaction) noexcept {
    CommandHeader header;
    header.requestId = ++requests_;
    header.document = document_;
    header.expectedRevision = AnyRevision;
    header.transactionId = transaction;
    return header;
}

GraphEditResult GraphSessionModel::Execute(const nodegraph::GraphCommandList& commands,
                                           const Text& title) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckStart(result)) {
        return result;
    }

    if (BracketOpen()) {
        return BusyResult();
    }

    const ResolvedTitle resolved(title);
    nodegraph::GraphCommandFailure failure;
    ++applying_;
    const CommandResult done =
        commands_.Execute(Header(0), session_->GetObject(), commands, resolved.View(), &failure);
    --applying_;
    return FromCommand(done, failure);
}

GraphEditResult GraphSessionModel::BeginInteraction(const Text& title,
                                                    GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    if (owner == nullptr) {
        return FailedResult(ErrorCode::InvalidArgument);
    }

    GraphEditResult result;
    if (!CheckStart(result)) {
        return result;
    }

    if (BracketOpen()) {
        return BusyResult();
    }

    const ResolvedTitle resolved(title);
    ++applying_;
    const CommandResult done =
        commands_.BeginInteraction(Header(0), session_->GetObject(), resolved.View());
    --applying_;
    if (done.IsSuccess()) {
        transaction_ = done.transactionId;
        owner_ = owner;
    }

    return FromCommand(done, {});
}

GraphEditResult
GraphSessionModel::UpdateInteraction(GraphInteractionOwner owner,
                                     const nodegraph::GraphCommandList& commands) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckStart(result)) {
        return result;
    }

    if (!BracketOpen()) {
        ForgetBracket();
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    if (owner == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    nodegraph::GraphCommandFailure failure;
    ++applying_;
    const CommandResult done =
        commands_.UpdateInteraction(Header(transaction_), commands, &failure);
    --applying_;
    return FromCommand(done, failure);
}

GraphEditResult GraphSessionModel::CommitInteraction(GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (!BracketOpen()) {
        ForgetBracket();
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    if (owner == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    ++applying_;
    const CommandResult done = commands_.CommitInteraction(Header(transaction_));
    --applying_;
    // 기록 자리를 못 잡은 실패는 bracket을 연 채 둔다(GraphCommands) — 닫혔을 때만 놓는다.
    if (!BracketOpen()) {
        ForgetBracket();
    }

    return FromCommand(done, {});
}

GraphEditResult GraphSessionModel::CancelInteraction(GraphInteractionOwner owner) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckChange(result)) {
        return result;
    }

    if (!BracketOpen()) {
        ForgetBracket();
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    if (owner == nullptr || owner != owner_) {
        return RejectedResult(CommandIssue::TransactionMismatch);
    }

    ++applying_;
    const CommandResult done = commands_.CancelInteraction(Header(transaction_));
    --applying_;
    if (!BracketOpen()) {
        ForgetBracket();
    }

    return FromCommand(done, {});
}

void GraphSessionModel::ForgetBracket() noexcept {
    transaction_ = 0;
    owner_ = nullptr;
}

GraphInteractionOwner GraphSessionModel::InteractionOwner() const noexcept {
    return BracketOpen() ? owner_ : nullptr;
}

bool GraphSessionModel::BracketOpen() const noexcept {
    // 저장한 id만 믿지 않는다 — 밖에서 취소된 빈 bracket은 Cancel 통지가 없다.
    return transaction_ != 0 && session_ != nullptr &&
           commands_.InteractionTransaction() == transaction_;
}

GraphEditResult GraphSessionModel::Undo() noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckStart(result)) {
        return result;
    }

    if (BracketOpen()) {
        return BusyResult();
    }

    ++applying_;
    const CommandResult done = edits_.Undo(Header(0));
    --applying_;
    return FromCommand(done, {});
}

GraphEditResult GraphSessionModel::Redo() noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    GraphEditResult result;
    if (!CheckStart(result)) {
        return result;
    }

    if (BracketOpen()) {
        return BusyResult();
    }

    ++applying_;
    const CommandResult done = edits_.Redo(Header(0));
    --applying_;
    return FromCommand(done, {});
}

bool GraphSessionModel::CanUndo() const noexcept {
    return graphs_ != nullptr && !BracketOpen() && graphs_->History().CanUndo().allowed;
}

bool GraphSessionModel::CanRedo() const noexcept {
    return graphs_ != nullptr && !BracketOpen() && graphs_->History().CanRedo().allowed;
}

bool GraphSessionModel::IsReadOnly() const noexcept {
    if (session_ == nullptr || graphs_ == nullptr || session_->IsBroken()) {
        return true;
    }

    const EditDocument* document = graphs_->Documents().Find(document_);
    return document == nullptr || document->IsReadOnly();
}

nodegraph::GraphIdSource* GraphSessionModel::Ids() noexcept {
    return session_ != nullptr ? &session_->Ids() : nullptr;
}

void GraphSessionModel::OnGraphEdited(const GraphEditSession& session,
                                      const nodegraph::GraphChangeBatch& batch) noexcept {
    (void)session;
    const bool own = OwnBatch(batch, applying_ > 0);
    // 밖에서(셸 CancelDocumentInteractions) 취소된 자기 bracket은 닫힌 것으로 둔다.
    if (!own && batch.cause == nodegraph::GraphChangeCause::Cancel) {
        ForgetBracket();
    }

    NotifyChanged(batch, own);
}

void GraphSessionModel::OnSessionClosing(GraphEditSession& session) noexcept {
    if (&session != session_) {
        return;
    }

    Detach();
    NotifyClosed();
}

} // namespace rocks::editor
