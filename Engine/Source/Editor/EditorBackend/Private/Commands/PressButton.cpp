#include <EditorBackend/Commands/EditCommands.h>

#include "../AssetEditing/ContentNoticeStep.h"
#include "ButtonPressRecorder.h"
#include "CommandValidation.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/EditorButtons.h>
#include <Object/EditorScriptScope.h>
#include <Object/ObjectRegistry.h>

// 에디터 버튼을 누르는 명령이다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 EI13b2b).
namespace rocks::editor {

namespace {

constexpr StringView PressButtonTitle = "Press Button";

// 함수가 도는 동안의 결과다.
struct PressOutcome {
    ErrorCode error = ErrorCode::None;
    uint32 targetIndex = NoTargetIndex;
    bool finished = true;
    ButtonPressFailure failure = ButtonPressFailure::None;
};

// 함수가 돌아온 뒤 누르기의 Transaction만 그대로 열려 있는지다. 함수가 그것을 끝내거나 취소하려
// 했거나, 자기 범위나 여러 프레임짜리 편집을 닫지 않았으면 거짓이다.
bool OnlyPressIsOpen(const TransactionHistory& history) noexcept {
    return !history.HoldRefused() && history.Depth() == 1 && history.OpenEditCount() == 0;
}

PressOutcome CallTargets(TransactionHistory& history, ButtonPressRecorder& recorder,
                         Span<const ObjectHandle> targets, Guid function, uint64 id,
                         StringView title) noexcept {
    PressOutcome outcome;
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    // 함수가 누르기의 Transaction을 끝내면 앞뒤 기록이 갈라진다. 끝내려는 것을 거절하고 실패로
    // 만든다.
    if (auto held = history.HoldOpen(id); !held) {
        outcome.error = held.Error();
        outcome.finished = false;
        outcome.failure = ButtonPressFailure::Stopped;
        return outcome;
    }

    // 프레임 사이에 부르므로 함수 안의 API가 쓸 실행 문맥을 연다.
    ObjectAccessScope current(access);
    EditorScriptScope scripts(registry, recorder);
    for (uint32 index = 0; index < targets.Size(); ++index) {
        const EditorButtonOutcome pressed =
            CallEditorButton(registry, access, targets[index], function);
        outcome.finished = pressed.finished;
        outcome.error = pressed.error;
        if (pressed.Succeeded() && !OnlyPressIsOpen(history)) {
            Log::Error(LogEditorBackend,
                       "The editor button '{Title}' left an edit open or tried to close the "
                       "transaction it ran in",
                       title);
            outcome.error = ErrorCode::Busy;
            outcome.failure = ButtonPressFailure::OpenEdit;
        }

        if (!pressed.finished && outcome.error == ErrorCode::None) {
            outcome.error = ErrorCode::NotReady;
        }

        if (outcome.error != ErrorCode::None) {
            if (outcome.failure == ButtonPressFailure::None) {
                outcome.failure =
                    pressed.finished ? ButtonPressFailure::Returned : ButtonPressFailure::Stopped;
            }

            outcome.targetIndex = index;
            break;
        }
    }

    history.ReleaseHold();
    return outcome;
}

// 달라진 값을 열린 Transaction에 넣고 문서에 알릴 단계를 더한다.
Result<void> RecordPress(TransactionHistory& history, ButtonPressRecorder& recorder,
                         uint64 id) noexcept {
    if (recorder.ChangedCount() == 0) {
        return Result<void>::Success();
    }

    if (auto recorded = history.RecordCaptured(id, recorder.Captures()); !recorded) {
        return recorded;
    }

    // 직접 쓰기는 변경 통지를 내지 않는다. 열린 문서와 미리보기는 이 단계의 알림으로 다시 읽는다.
    // 기록부는 Registry보다 먼저 부서지므로 단계는 그 할당기로 만든다.
    auto notice = UniquePtr<ContentNoticeStep>::TryMake(history.Registry().ObjectAllocator());
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    UniquePtr<StructuralStep> step = Move(notice.Value());
    return history.RecordStructural(step);
}

// 되돌리지 못한 객체의 패키지를 dirty로 둔다(값이 디스크와 다를 수 있다).
void MarkKeptChanges(TransactionHistory& history, ButtonPressRecorder& recorder) noexcept {
    for (const ObjectCapture& capture : recorder.Captures()) {
        if (!capture.IsEmpty()) {
            const ObjectHandle object = capture.Object();
            history.MarkPackages(Span<const ObjectHandle>(&object, 1));
        }
    }
}

// 취소하지 못한 누르기를 닫는다. 값은 바뀐 채이므로 뜬 값을 기록에 넣어 사용자가 실행 취소할 수
// 있게 한다. 넣지도 못하면 패키지를 dirty로 둔다. 열어 두면 뒤의 편집이 모두 이 Transaction에 든다.
void CloseUnreverted(TransactionHistory& history, ButtonPressRecorder& recorder, uint64 id,
                     StringView title) noexcept {
    if (auto recorded = history.RecordCaptured(id, recorder.Captures()); !recorded) {
        MarkKeptChanges(history, recorder);
    }

    if (auto ended = history.End(id); !ended) {
        Log::Error(LogEditorBackend, "The transaction '{Title}' could not be closed ({Error})",
                   title, ErrorCodeName(ended.Error()));
    }
}

// 실패한 누르기를 모두 되돌린다. 뒤의 편집부터 되돌린 뒤, 뜬 값을 되쓴다.
bool RevertPress(TransactionHistory& history, ButtonPressRecorder& recorder, uint64 id,
                 StringView title) noexcept {
    // 함수가 겹쳐 열고 닫지 않은 범위를 닫는다.
    while (history.OpenId() == id && history.Depth() > 1 && history.End(id)) {
    }

    auto canceled = history.Cancel(id);
    if (!canceled) {
        Log::Error(LogEditorBackend,
                   "The editor button '{Title}' failed and its changes could not be reverted "
                   "({Error})",
                   title, ErrorCodeName(canceled.Error()));
        CloseUnreverted(history, recorder, id, title);
        return false;
    }

    const TransactionOutcome& outcome = canceled.Value();
    bool reverted = !recorder.MissedChange();
    if (outcome.objects.failed != 0 || outcome.structuralFailed != 0 || outcome.incomplete) {
        Log::Error(LogEditorBackend,
                   "The editor button '{Title}' failed and left {Count} object(s) changed "
                   "({Error})",
                   title, outcome.objects.failed, ErrorCodeName(outcome.objects.firstError));
        reverted = false;
    }

    if (recorder.ChangedCount() != 0) {
        auto written = history.RevertCaptured(recorder.Captures(), title, recorder.MissedChange());
        const ErrorCode error = written ? written.Value().objects.firstError : written.Error();
        if (!written || written.Value().objects.failed != 0) {
            Log::Error(LogEditorBackend,
                       "The editor button '{Title}' failed and its changes could not be reverted "
                       "({Error})",
                       title, ErrorCodeName(error));
            MarkKeptChanges(history, recorder);
            reverted = false;
        }
    }

    if (recorder.MissedChange()) {
        Log::Error(LogEditorBackend,
                   "The editor button '{Title}' failed; an object it used could not be captured, "
                   "so its changes to that object are kept",
                   title);
    }

    return reverted;
}

} // namespace

ButtonPressResult EditCommands::PressButton(const CommandHeader& header,
                                            Span<const ObjectHandle> targets, Guid function,
                                            StringView title) noexcept {
    ButtonPressResult result;
    // 부르기 전에 돌아가는 길은 모두 거부다.
    result.failure = ButtonPressFailure::Rejected;
    CommandResult& command = result.command;
    command = StartResult(header);
    EditDocument* document = nullptr;
    if (!CheckDocument(documents_, header, true, document, command)) {
        return result;
    }

    TransactionHistory& history = document->History();
    if (!CheckTargets(*document, history.Registry(), history.Access(), targets, command)) {
        return result;
    }

    // 같은 Registry를 고치는 다른 문서의 버튼이 도는 중이다. 관찰하는 구간은 겹쳐 열 수 없다.
    if (history.Registry().ObservesEditorWrites()) {
        Reject(command, CommandIssue::Busy, NoTargetIndex, ErrorCode::Busy);
        return result;
    }

    if (auto idle = history.CheckIdle(); !idle) {
        Reject(command, CommandIssue::Busy, NoTargetIndex, idle.Error());
        return result;
    }

    if (auto settled = document->CheckSelectionEntry(); !settled) {
        Reject(command, EntryIssue(settled.Error()), NoTargetIndex, settled.Error());
        return result;
    }

    if (CheckRevision(header, *document, command)) {
        return result;
    }

    // 함수가 선택 목록이나 버튼 글을 바꿀 수 있다. 부르는 쪽의 목록과 글을 다시 읽지 않는다.
    Array<ObjectHandle> objects(allocator_);
    String ownTitle(allocator_);
    Result<void> copied = objects.TryAppend(targets);
    if (copied) {
        copied = ownTitle.TryAssign(title.IsEmpty() ? PressButtonTitle : title);
    }

    if (!copied) {
        result.failure = ButtonPressFailure::Stopped;
        Fail(command, copied.Error());
        command.revision = document->Revision();
        return result;
    }

    const StringView scopeTitle = ownTitle.View();
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        result.failure = ButtonPressFailure::Stopped;
        Fail(command, begun.Error());
        command.revision = document->Revision();
        return result;
    }

    const uint64 id = begun.Value();
    ButtonPressRecorder recorder(allocator_, history);
    const PressOutcome pressed =
        CallTargets(history, recorder, objects.View(), function, id, scopeTitle);
    result.finished = pressed.finished;
    result.failure = pressed.failure;
    ErrorCode error = pressed.error;
    command.targetIndex = pressed.targetIndex;
    // 실패했어도 달라진 것만 되쓴다(읽기만 한 객체에 통지가 가지 않게).
    if (auto kept = recorder.KeepChanges(); !kept && error == ErrorCode::None) {
        error = kept.Error();
        result.failure = ButtonPressFailure::Record;
    }

    result.changedObjects = recorder.ChangedCount();
    if (error == ErrorCode::None) {
        if (auto recorded = RecordPress(history, recorder, id); !recorded) {
            error = recorded.Error();
            result.failure = ButtonPressFailure::Record;
        }
    }

    if (error == ErrorCode::None) {
        CloseScope(history, id);
    } else {
        result.reverted = RevertPress(history, recorder, id, scopeTitle);
        if (!result.reverted) {
            history.NoteUnrecorded();
        }

        Fail(command, error);
    }

    command.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
