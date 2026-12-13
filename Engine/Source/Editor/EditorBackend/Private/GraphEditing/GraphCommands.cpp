#include <EditorBackend/GraphEditing/GraphCommands.h>

#include "../Commands/CommandValidation.h"
#include "GraphPatchStep.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

namespace {

// 이름을 주지 않은 그래프 명령의 범위 이름이다(8.7절).
constexpr StringView DefaultGraphTitle = "Edit Graph";

StringView TitleOrDefault(StringView title) noexcept {
    return title.IsEmpty() ? DefaultGraphTitle : title;
}

// 객체 잡기(Hold) 거부를 결과로 채운다: 인코딩 고정·처리 중은 Busy, 사라진 객체는 StaleTarget,
// 그 밖(필드 주소가 바뀐 고장 등)은 DocumentRule이다.
void RejectHold(CommandResult& result, ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::Busy:
        Reject(result, CommandIssue::Busy, NoTargetIndex, error);
        return;
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        Reject(result, CommandIssue::StaleTarget, 0, error);
        return;
    case ErrorCode::ShuttingDown:
        Reject(result, CommandIssue::ShuttingDown, NoTargetIndex, error);
        return;
    default:
        Reject(result, CommandIssue::DocumentRule, NoTargetIndex, error);
        return;
    }
}

// mutator 명령 적용 실패를 결과로 채운다. 검증 위반(InvalidArgument)은 Rejected·DocumentRule(실패한
// 명령 번호), 그 밖(할당 등)은 Failed다 — 둘 다 mutator가 되돌려 쓴 것이 없다.
void ReportExecuteFailure(CommandResult& result, ErrorCode error,
                          const nodegraph::GraphCommandFailure& failure) noexcept {
    if (error == ErrorCode::InvalidArgument) {
        Reject(result, CommandIssue::DocumentRule, failure.command, error);
        return;
    }

    Fail(result, error);
}

} // namespace

void GraphCommands::RevertUnrecorded(GraphEditSession& session, nodegraph::GraphPatch& patch,
                                     ErrorCode cause) noexcept {
    auto held = session.Hold();
    Result<void> reverted = held ? session.Mutator().Undo(detail::GraphBackendSource, patch)
                                 : Result<void>::Failure(held.Error());
    if (!reverted) {
        Log::Error(LogEditorBackend,
                   "A graph edit could not be recorded ({Error}) nor reverted ({Revert}); the "
                   "graph keeps the edit without an undo step",
                   ErrorCodeName(cause), ErrorCodeName(reverted.Error()));
    }
}

Result<void> GraphCommands::RecordPatch(TransactionHistory& history, GraphEditSession& session,
                                        nodegraph::GraphPatch& patch) noexcept {
    auto made =
        UniquePtr<detail::GraphPatchStep>::TryMake(history.GetAllocator(), session, Move(patch));
    if (!made) {
        // 할당이 실패하면 인자는 옮겨지지 않았다 — patch로 되돌린다.
        RevertUnrecorded(session, patch, made.Error());
        return Result<void>::Failure(made.Error());
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = history.RecordStructural(step); !recorded) {
        // 실패하면 단계는 호출자에게 남는다(RecordStructural 계약).
        auto* graphStep = static_cast<detail::GraphPatchStep*>(step.Get());
        if (auto reverted = graphStep->Revert(); !reverted) {
            Log::Error(LogEditorBackend,
                       "A graph edit could not be recorded ({Error}) nor reverted ({Revert}); "
                       "the graph keeps the edit without an undo step",
                       ErrorCodeName(recorded.Error()), ErrorCodeName(reverted.Error()));
        }

        return recorded;
    }

    session.RecordOverrides();
    return Result<void>::Success();
}

GraphCommands::GraphCommands(GraphEditing& graphs) noexcept : graphs_(graphs) {
}

GraphCommands::~GraphCommands() {
    if (bracketSession_ != nullptr) {
        platform::Fatal("Graph commands are destroyed with an open graph interaction; commit or "
                        "cancel it first (CancelDocumentInteractions)");
    }
}

bool GraphCommands::CheckSession(const CommandHeader& header, ObjectHandle object,
                                 EditDocument*& document, GraphEditSession*& session,
                                 CommandResult& result) noexcept {
    if (!CheckDocument(graphs_.Documents(), header, true, document, result)) {
        return false;
    }

    AssetDocument* asset = document->AsAssetDocument();
    if (asset == nullptr) {
        Reject(result, CommandIssue::UnsupportedDocument);
        return false;
    }

    session = graphs_.Find(asset->GetAssetId(), object);
    if (session == nullptr) {
        Reject(result, CommandIssue::InvalidTarget, 0);
        return false;
    }

    // 그 세션의 통지 콜백 안이다 — 바깥 patch가 아직 기록되지 않아 안쪽 patch가 먼저 기록되면
    // 기록부 순서가 mutator LIFO와 어긋난다.
    if (session->notifying_ > 0 || session->InteractionOpen()) {
        Reject(result, CommandIssue::Busy, NoTargetIndex, ErrorCode::Busy);
        return false;
    }

    session->SyncBroken();
    if (session->IsBroken()) {
        Reject(result, CommandIssue::DocumentRule, NoTargetIndex, ErrorCode::DependencyFailed);
        return false;
    }

    return true;
}

bool GraphCommands::CheckBracket(const CommandHeader& header, EditDocument*& document,
                                 CommandResult& result) noexcept {
    if (bracketSession_ == nullptr || header.document != bracketDocumentId_ ||
        header.transactionId != bracketTransaction_) {
        Reject(result, CommandIssue::TransactionMismatch);
        return false;
    }

    return CheckDocument(graphs_.Documents(), header, true, document, result, false, true);
}

CommandResult GraphCommands::Execute(const CommandHeader& header, ObjectHandle object,
                                     const nodegraph::GraphCommandList& commands, StringView title,
                                     nodegraph::GraphCommandFailure* failure) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    GraphEditSession* session = nullptr;
    if (!CheckSession(header, object, document, session, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    // 객체를 범위보다 먼저 잡는다(인코딩 고정이면 아무것도 열지 않고 Rejected).
    auto held = session->Hold();
    if (!held) {
        RejectHold(result, held.Error());
        return result;
    }

    TransactionHistory& history = document->History();
    auto begun = history.Begin(TitleOrDefault(title));
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    if (auto reserved = history.ReserveStructural(1); !reserved) {
        Fail(result, reserved.Error());
        CloseScope(history, begun.Value());
        result.revision = document->Revision();
        return result;
    }

    nodegraph::GraphCommandFailure local;
    nodegraph::GraphCommandFailure& reason = failure != nullptr ? *failure : local;
    nodegraph::GraphMutator& mutator = session->Mutator();
    auto patch = mutator.Execute(detail::GraphBackendSource, mutator.Revision(), commands, &reason);
    held.Value().Reset();
    if (!patch) {
        history.CancelReservation(1);
        ReportExecuteFailure(result, patch.Error(), reason);
    } else if (patch.Value().OpCount() == 0) {
        history.CancelReservation(1);
    } else if (auto recorded = RecordPatch(history, *session, patch.Value()); !recorded) {
        history.CancelReservation(1);
        Fail(result, recorded.Error());
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult GraphCommands::BeginInteraction(const CommandHeader& header, ObjectHandle object,
                                              StringView title) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    GraphEditSession* session = nullptr;
    if (!CheckSession(header, object, document, session, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto held = session->Hold();
    if (!held) {
        RejectHold(result, held.Error());
        return result;
    }

    held.Value().Reset();
    TransactionHistory& history = document->History();
    auto begun = history.Begin(TitleOrDefault(title));
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    if (auto exclusive = history.BeginExclusiveInteraction(); !exclusive) {
        CloseScope(history, begun.Value());
        Reject(result, CommandIssue::Busy, NoTargetIndex, exclusive.Error());
        result.revision = document->Revision();
        return result;
    }

    if (auto opened = session->Mutator().BeginInteraction(detail::GraphBackendSource); !opened) {
        history.EndExclusiveInteraction();
        CloseScope(history, begun.Value());
        Fail(result, opened.Error());
        result.revision = document->Revision();
        return result;
    }

    document->AdjustOpenDrags(1);
    bracketSession_ = session;
    bracketDocument_ = document;
    bracketDocumentId_ = header.document;
    bracketTransaction_ = begun.Value();
    result.transactionId = begun.Value();
    result.revision = document->Revision();
    return result;
}

CommandResult GraphCommands::UpdateInteraction(const CommandHeader& header,
                                               const nodegraph::GraphCommandList& commands,
                                               nodegraph::GraphCommandFailure* failure) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckBracket(header, document, result)) {
        return result;
    }

    result.transactionId = bracketTransaction_;
    auto held = bracketSession_->Hold();
    if (!held) {
        RejectHold(result, held.Error());
        result.revision = document->Revision();
        return result;
    }

    nodegraph::GraphCommandFailure local;
    nodegraph::GraphCommandFailure& reason = failure != nullptr ? *failure : local;
    nodegraph::GraphMutator& mutator = bracketSession_->Mutator();
    auto patch = mutator.Execute(detail::GraphBackendSource, mutator.Revision(), commands, &reason);
    if (!patch) {
        ReportExecuteFailure(result, patch.Error(), reason);
    }

    result.revision = document->Revision();
    return result;
}

CommandResult GraphCommands::CommitInteraction(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckBracket(header, document, result)) {
        return result;
    }

    result.transactionId = bracketTransaction_;
    TransactionHistory& history = document->History();
    // 기록 자리를 먼저 잡는다(구조 진입 검사가 배타 표지를 보므로 잠깐 내린다). 잡은 뒤 표지를
    // 다시 세운다 — 확정 통지 콜백 안의 다른 명령은 bracket 동안처럼 Busy다(확보한 칸의 기록은
    // 진입 검사를 다시 하지 않는다). 못 잡으면 bracket을 연 채 둔다(값 끌기 CommitInteractive와
    // 같다). 표지는 ClearBracket이 내린다.
    history.EndExclusiveInteraction();
    auto reserved = history.ReserveStructural(1);
    if (auto restored = history.BeginExclusiveInteraction(); !restored) {
        Log::Error(LogEditorBackend,
                   "A graph interaction could not restore its exclusive marker ({Error})",
                   ErrorCodeName(restored.Error()));
    }

    if (!reserved) {
        Fail(result, reserved.Error());
        result.revision = document->Revision();
        return result;
    }

    GraphEditSession& session = *bracketSession_;
    auto held = session.Hold();
    if (!held) {
        history.CancelReservation(1);
        RejectHold(result, held.Error());
        result.revision = document->Revision();
        return result;
    }

    auto patch = session.Mutator().EndInteraction(detail::GraphBackendSource);
    held.Value().Reset();
    if (!patch) {
        history.CancelReservation(1);
        Fail(result, patch.Error());
        result.revision = document->Revision();
        return result;
    }

    // 확정이 bracket 동안 미룬 등록표 반영을 처리한다 — 실패했으면 세션을 고장으로 둔다.
    session.SyncBroken();
    if (patch.Value().OpCount() == 0) {
        history.CancelReservation(1);
    } else if (auto recorded = RecordPatch(history, session, patch.Value()); !recorded) {
        history.CancelReservation(1);
        Fail(result, recorded.Error());
    }

    const uint64 transaction = bracketTransaction_;
    ClearBracket();
    CloseScope(history, transaction);
    result.revision = document->Revision();
    return result;
}

CommandResult GraphCommands::CancelInteraction(const CommandHeader& header) noexcept {
    CommandResult result = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckBracket(header, document, result)) {
        return result;
    }

    result.transactionId = bracketTransaction_;
    if (auto canceled = CancelOpen(); !canceled) {
        Fail(result, canceled.Error());
    }

    result.revision = document->Revision();
    return result;
}

Result<usize> GraphCommands::CancelDocumentInteractions(DocumentId document) noexcept {
    if (bracketSession_ == nullptr || bracketDocumentId_ != document) {
        return Result<usize>::Success(0);
    }

    if (auto canceled = CancelOpen(); !canceled) {
        return Result<usize>::Failure(canceled.Error());
    }

    return Result<usize>::Success(1);
}

Result<void> GraphCommands::CancelOpen() noexcept {
    auto held = bracketSession_->Hold();
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    if (auto canceled = bracketSession_->Mutator().CancelInteraction(detail::GraphBackendSource);
        !canceled) {
        return canceled;
    }

    held.Value().Reset();
    bracketSession_->SyncBroken();
    // 바깥 묶음은 그대로 둔다 — Cancel이 아니라 End로 닫는다(값 끌기 CancelInteractive와 같다).
    TransactionHistory& history = bracketDocument_->History();
    const uint64 transaction = bracketTransaction_;
    ClearBracket();
    CloseScope(history, transaction);
    return Result<void>::Success();
}

void GraphCommands::ClearBracket() noexcept {
    bracketDocument_->History().EndExclusiveInteraction();
    bracketDocument_->AdjustOpenDrags(-1);
    bracketSession_ = nullptr;
    bracketDocument_ = nullptr;
    bracketDocumentId_ = DocumentId{};
    bracketTransaction_ = 0;
}

} // namespace rocks::editor
