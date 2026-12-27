#include <EditorBackend/Commands/EditCommands.h>

#include "../AssetEditing/ContentNoticeStep.h"
#include "ButtonPressRecorder.h"
#include "CommandValidation.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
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
};

// 함수가 돌아온 뒤 누르기의 Transaction만 그대로 열려 있는지다. 함수가 스스로 끝냈거나, 자기 범위나
// 여러 프레임짜리 편집을 닫지 않았으면 거짓이다.
bool OnlyPressIsOpen(const TransactionHistory& history, uint64 id) noexcept {
    return history.OpenId() == id && history.Depth() == 1 && history.OpenEditCount() == 0;
}

PressOutcome CallTargets(TransactionHistory& history, ButtonPressRecorder& recorder,
                         Span<const ObjectHandle> targets, Guid function, uint64 id,
                         StringView title) noexcept {
    PressOutcome outcome;
    ObjectRegistry& registry = history.Registry();
    const ObjectAccessContext& access = history.Access();
    // 프레임 사이에 부르므로 함수 안의 API가 쓸 실행 문맥을 연다.
    ObjectAccessScope current(access);
    EditorScriptScope scripts(registry, recorder);
    for (uint32 index = 0; index < targets.Size(); ++index) {
        const EditorButtonOutcome pressed =
            CallEditorButton(registry, access, targets[index], function);
        outcome.finished = pressed.finished;
        outcome.error = pressed.error;
        if (pressed.Succeeded() && !OnlyPressIsOpen(history, id)) {
            Log::Error(LogEditorBackend,
                       "The editor button '{Title}' left an edit open or closed the transaction it "
                       "ran in",
                       title);
            outcome.error = ErrorCode::Busy;
        }

        if (!pressed.finished && outcome.error == ErrorCode::None) {
            outcome.error = ErrorCode::NotReady;
        }

        if (outcome.error != ErrorCode::None) {
            outcome.targetIndex = index;
            break;
        }
    }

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

// 실패한 누르기를 모두 되돌린다. 뒤의 편집부터 되돌린 뒤, 기록에 넣지 못한 뜬 값을 되쓴다.
bool RevertPress(TransactionHistory& history, ButtonPressRecorder& recorder,
                 StringView title) noexcept {
    bool reverted = !recorder.MissedChange();
    // 함수가 이 Transaction을 끝내고 새로 연 것이 남았으면 그것도 함수의 편집이다.
    if (const uint64 open = history.OpenId(); open != 0) {
        reverted = CancelFailedEdit(history, open, title) && reverted;
        // 취소하지 못하면 CancelFailedEdit가 한 겹을 닫는다. 함수가 겹쳐 연 것까지 닫는다.
        while (history.OpenId() == open && history.End(open)) {
        }
    }

    if (recorder.ChangedCount() != 0) {
        auto written = history.RevertCaptured(recorder.Captures(), title);
        const ErrorCode error = written ? written.Value().objects.firstError : written.Error();
        if (!written || written.Value().objects.failed != 0) {
            Log::Error(LogEditorBackend,
                       "The editor button '{Title}' failed and its changes could not be reverted "
                       "({Error})",
                       title, ErrorCodeName(error));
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

    const StringView scopeTitle = title.IsEmpty() ? PressButtonTitle : title;
    auto begun = history.Begin(scopeTitle);
    if (!begun) {
        Fail(command, begun.Error());
        command.revision = document->Revision();
        return result;
    }

    const uint64 id = begun.Value();
    ButtonPressRecorder recorder(allocator_, history);
    const PressOutcome pressed = CallTargets(history, recorder, targets, function, id, scopeTitle);
    result.finished = pressed.finished;
    ErrorCode error = pressed.error;
    command.targetIndex = pressed.targetIndex;
    // 실패했어도 달라진 것만 되쓴다(읽기만 한 객체에 통지가 가지 않게).
    if (auto kept = recorder.KeepChanges(); !kept && error == ErrorCode::None) {
        error = kept.Error();
    }

    result.changedObjects = recorder.ChangedCount();
    if (error == ErrorCode::None) {
        if (auto recorded = RecordPress(history, recorder, id); !recorded) {
            error = recorded.Error();
        }
    }

    if (error == ErrorCode::None) {
        CloseScope(history, id);
    } else {
        result.reverted = RevertPress(history, recorder, scopeTitle);
        Fail(command, error);
    }

    command.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
