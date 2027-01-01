#include "AgentChatMarkdown.h"
#include "AgentChatPath.h"
#include "AgentPicture.h"
#include "AgentViewCamera.h"
#include "AgentViewPainter.h"
#include "AssistantComposer.h"
#include "AssistantFindBar.h"
#include "AssistantInput.h"
#include "AssistantMentionList.h"
#include "AssistantPanel.h"
#include "AssistantRequestCard.h"
#include "AssistantStyle.h"
#include "AssistantText.h"
#include "AssistantTranscript.h"
#include "EditorAgentLog.h"
#include "EditorAgentService.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAgent/AgentChatUserSettings.generated.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ElementHelpExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <RasterCodec/RasterDecode.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

Result<void> CloneAll(Span<const AgentChatAttachment> from, Allocator& allocator,
                      Array<AgentChatAttachment>& to) noexcept {
    for (const AgentChatAttachment& attachment : from) {
        auto copy = attachment.TryClone(allocator);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto added = to.TryPushBack(Move(copy.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 보낸 말에 붙인 것을 다시 보낼 수 있게 복사한다. 그림은 디스크에서 읽고, 파일이 없는 것은 뺀다.
Result<void> CloneSaid(const AgentChat& chat, const AgentChatEntry& said, Allocator& allocator,
                       Array<AgentChatAttachment>& to) noexcept {
    if (auto cloned = CloneAll(said.attachments.View(), allocator, to); !cloned) {
        return cloned;
    }

    for (usize index = to.Size(); index > 0; --index) {
        AgentChatAttachment& copy = to[index - 1];
        if (copy.kind != AgentChatAttachmentKind::Image || !copy.image.IsEmpty()) {
            continue;
        }

        auto read = chat.CopyPicture(said.number, index - 1, copy.image);
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (!read) {
            static_cast<void>(to.TryRemoveAt(index - 1));
        }
    }

    return Result<void>::Success();
}

// 화면 요소를 묻기만 한 대화다. 한 말이 없는 대화도 그렇다.
bool AsksOnlyAboutElements(const AgentChat& chat) noexcept {
    for (const AgentChatEntry& entry : chat.Entries()) {
        bool asks = entry.kind != AgentChatEntryKind::User;
        for (const AgentChatAttachment& attachment : entry.attachments) {
            asks = asks || attachment.kind == AgentChatAttachmentKind::Element;
        }

        if (!asks) {
            return false;
        }
    }

    return true;
}

} // namespace

AgentChatSession* AssistantPanel::Find(StringView id) const noexcept {
    for (const UniquePtr<AgentChatSession>& session : args_.library.Chats()) {
        if (session->Record().id.View() == id) {
            return session.Get();
        }
    }

    return nullptr;
}

const AgentChatEntry* AssistantPanel::SaidIn(uint64 turn) const noexcept {
    if (const AgentChat* const chat = Chat(); chat != nullptr) {
        for (const AgentChatEntry& entry : chat->Entries()) {
            if (entry.turn == turn && entry.kind == AgentChatEntryKind::User) {
                return &entry;
            }
        }
    }

    return nullptr;
}

Array<AgentChatAttachment>* AssistantPanel::Attached() noexcept {
    const AgentChatSession* const session = args_.library.Current();
    return session != nullptr && session->Access() == AgentChatAccess::Open && Chat() != nullptr
               ? &Chat()->Draft().attachments
               : nullptr;
}

void AssistantPanel::Focus() noexcept {
    composer_->Focus();
}

SharedPtr<ui::Element> AssistantPanel::FocusDelegate() const noexcept {
    return composer_ ? composer_->Input().FocusDelegate() : SharedPtr<ui::Element>();
}

void AssistantPanel::Ask(Text&& title, Text&& message, Delegate<void()>&& confirmed) noexcept {
    // 앞 물음이 열려 있으면 모달이라 여기에 오지 못한다.
    question_ = parts_.Make<ui::MessageDialog>(parts_.Shaper(), parts_.GetPlatform());
    auto run = SharedPtr<Delegate<void()>>::TryMake(allocator_, Move(confirmed));
    if (question_ && run) {
        parts_.Check(question_->Initialize({.category = ui::AppMessageCategory::Warning,
                                            .type = ui::AppMessageType::YesNo,
                                            .message = Move(message),
                                            .title = Move(title)}));
        parts_.Check(question_->Show(
            *this, ui::MessageDialog::ResultCallback::CreateLambda(
                       [run = Move(run.Value())](ui::AppReturnType result) noexcept {
                           if (result == ui::AppReturnType::Yes) {
                               run->Execute();
                           }
                       })));
    }

    if (auto shown = parts_.Take(); !shown) {
        Log::Error(LogEditorAgent, "The question could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

// ---- 대화의 요소 ----

const AgentChat* AssistantPanel::ShownChat() const noexcept {
    // 다른 대화를 막 열었으면 다음 Refresh까지는 앞의 것이다.
    const AgentChatSession* const session = Find(shownChat_.View());
    return session != nullptr ? session->Chat() : nullptr;
}

void AssistantPanel::FocusInput() noexcept {
    composer_->Focus();
}

void AssistantPanel::SetFold(uint64 entry, AgentChatFold fold) noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        // 누른 머리가 제자리에 남는다.
        transcript_->HoldPlace();
        chat->SetFold(entry, fold);
    }
}

void AssistantPanel::SetCardFold(uint64 entry, AgentChatFold fold) noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        transcript_->HoldPlace();
        chat->SetCardFold(entry, fold);
    }
}

void AssistantPanel::Answer(uint64 request, usize answer, StringView note) noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        chat->Answer(request, answer, note);
        if (!note.IsEmpty() && !chat->Waiting().IsEmpty()) {
            // 까닭을 답으로 받지 못하는 에이전트에게는 다음 말로 간다.
            args_.library.Continue(*args_.library.Current());
        }

        // 카드의 단추가 사라지므로 쓰던 자리로 돌아간다.
        composer_->Focus();
    }
}

void AssistantPanel::SetQuestionAnswer(uint64 request, usize question, StringView text) noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        chat->SetQuestionAnswer(request, question, text);
    }
}

void AssistantPanel::Copy(StringView text) noexcept {
    const auto write = parts_.GetPlatform().writeClipboardText;
    const Result<void> copied =
        write != nullptr ? write(text) : Result<void>::Failure(ErrorCode::Unsupported);
    if (!copied) {
        Log::Warning(LogEditorAgent, "The text could not be copied ({Error})",
                     ErrorCodeName(copied.Error()));
    }
}

void AssistantPanel::CopyAnswer(uint64 turn) noexcept {
    if (const AgentChat* const chat = Chat(); chat != nullptr) {
        StringBuilder<1024> text(allocator_);
        WriteAgentChatAnswer(*chat, turn, text);
        Copy(text.View());
    }
}

void AssistantPanel::EditMessage(uint64 entry) noexcept {
    AgentChat* const chat = Chat();
    const AgentChatEntry* const said = chat != nullptr ? chat->Entry(entry) : nullptr;
    if (said == nullptr) {
        return;
    }

    Array<AgentChatAttachment> attached(allocator_);
    AgentChatWaiting& draft = chat->Draft();
    if (CloneSaid(*chat, *said, allocator_, attached) && draft.text.TryAssign(said->text.View())) {
        draft.attachments = Move(attached);
        composer_->ReadDraft();
        composer_->Focus();
        dirty_ = true;
    }
}

bool AssistantPanel::HasMessage(uint64 turn) const noexcept {
    return SaidIn(turn) != nullptr;
}

bool AssistantPanel::MaySend() const noexcept {
    const AgentChat* const chat = Chat();
    return chat != nullptr && !chat->IsWorking() &&
           args_.library.Current()->Access() == AgentChatAccess::Open;
}

void AssistantPanel::KeepWaiting() noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        chat->KeepWaiting();
    }
}

void AssistantPanel::Retry(uint64 turn, bool undoFirst) noexcept {
    if (!HasMessage(turn) || !MaySend()) {
        return;
    }

    if (undoFirst) {
        for (const AgentChatEntry& entry : Chat()->Entries()) {
            if (entry.turn != turn || entry.kind != AgentChatEntryKind::Changes) {
                continue;
            }

            // 되돌리지 못했으면 같은 일을 겹쳐 시키지 않는다.
            if (!TakeBack(entry)) {
                return;
            }

            break;
        }
    }

    // 보내면 항목의 자리가 옮겨지므로 먼저 복사한다.
    const AgentChatEntry* const said = SaidIn(turn);
    String text(allocator_);
    Array<AgentChatAttachment> attached(allocator_);
    if (said != nullptr && text.TryAssign(said->text.View()) &&
        CloneSaid(*Chat(), *said, allocator_, attached) &&
        args_.library.Send(text.View(), Move(attached))) {
        transcript_->Follow();
    }

    dirty_ = true;
}

// ---- 되돌리기 ----

const AgentChatEntry* AssistantPanel::ChangesOf(uint64 entry) const noexcept {
    const AgentChat* const chat = Chat();
    const AgentChatEntry* const found = chat != nullptr ? chat->Entry(entry) : nullptr;
    return found != nullptr && found->kind == AgentChatEntryKind::Changes ? found : nullptr;
}

StringView AssistantPanel::ProjectFolder() const noexcept {
    return context_.assets != nullptr && context_.assets->IsOpen()
               ? context_.assets->Layout().Root()
               : StringView();
}

uint64 AssistantPanel::ChangesStamp() const noexcept {
    const AgentChat* const chat = Chat();
    // 파일의 상태는 에이전트가 일을 마칠 때 바뀐다.
    return HashCombine(args_.tools.ReversalStamp(),
                       chat != nullptr ? chat->Turns().Size() * 2 + (chat->IsWorking() ? 1 : 0)
                                       : 0);
}

AgentReversalBlock AssistantPanel::JudgeChanges(uint64 entry,
                                                AgentChangeSummary& summary) noexcept {
    const AgentChatEntry* const changes = ChangesOf(entry);
    if (changes == nullptr) {
        return AgentReversalBlock::OtherLevel;
    }

    const AgentReversalBlock block = args_.tools.Reversal().Judge(changes->edits.View(), summary);
    if (block == AgentReversalBlock::None) {
        // Ctrl+Z로 오간 것도 저장해 두어 에디터를 다시 켠 뒤에도 맞게 한다.
        const usize lines = summary.LineCount();
        Chat()->SetReverted(entry, lines > 0 && summary.Count(AgentChangeState::Reversed) +
                                                        summary.Count(AgentChangeState::Undone) ==
                                                    lines);
    }

    return Chat()->IsWorking() && block != AgentReversalBlock::OtherLevel
               ? AgentReversalBlock::ChatWorking
               : block;
}

bool AssistantPanel::HasUndoableChanges(uint64 turn) const noexcept {
    const AgentChat* const chat = Chat();
    if (chat == nullptr || chat->IsWorking()) {
        return false;
    }

    for (const AgentChatEntry& entry : chat->Entries()) {
        if (entry.turn == turn && entry.kind == AgentChatEntryKind::Changes) {
            AgentChangeSummary summary(allocator_);
            if (!summary.Build(entry.edits.View())) {
                return false;
            }

            // 레벨은 막혔는데 파일만 되돌리면 같은 일이 레벨에 겹친다.
            if (summary.LineCount() > 0 &&
                args_.tools.Reversal().Judge(entry.edits.View(), summary) !=
                    AgentReversalBlock::None) {
                return false;
            }

            bool undoes = summary.Count(AgentChangeState::Applied) > 0;
            for (usize index = 0; !undoes && index < entry.files.Size(); ++index) {
                undoes = FileState(entry.number, index) == AgentFileState::Applied;
            }

            return undoes;
        }
    }

    return false;
}

bool AssistantPanel::TellReversal(uint64 entry, const AgentReversalResult& result,
                                  bool redone) noexcept {
    dirty_ = true;
    if (!result.command.IsSuccess() || result.outcome.canceled) {
        Log::Warning(LogEditorAgent, "The changes of an answer could not be taken back ({Error})",
                     ErrorCodeName(result.command.error));
        navigator_.Tell(redone ? Loc("EditorAgent.Changes.RedoFailed",
                                     "The changes could not be applied again. Nothing was changed.")
                               : Loc("EditorAgent.Changes.UndoFailed",
                                     "The changes could not be undone. Nothing was changed."));
        return false;
    }

    const AgentChatEntry* const changes = ChangesOf(entry);
    if (changes == nullptr || result.outcome.transaction == 0) {
        return true;
    }

    // 모르면 에이전트가 다시 적용하려 든다.
    StringBuilder<256> note(allocator_);
    note.Append(redone ? "The user applied again your level edits:"
                       : "The user undid your level edits:");
    for (const AgentLevelEditRecord& edit : changes->edits) {
        note.Append(" \"").Append(edit.title.View()).Append("\"");
    }

    if (result.outcome.kept > 0) {
        note.AppendFormat(" ({} changes stay as they are)", result.outcome.kept);
    }

    note.Append(redone ? "." : ". Do not make them again unless asked.");
    Chat()->Note(note.View());
    return true;
}

void AssistantPanel::UndoChanges(uint64 entry, Span<const AgentChangeKey> excluded) noexcept {
    if (const AgentChatEntry* const changes = ChangesOf(entry);
        changes != nullptr && !Chat()->IsWorking()) {
        static_cast<void>(TellReversal(
            entry,
            args_.tools.Reversal().Undo(changes->edits.View(), excluded, CommandOrigin::User),
            false));
    }
}

void AssistantPanel::RedoChanges(uint64 entry) noexcept {
    if (const AgentChatEntry* const changes = ChangesOf(entry);
        changes != nullptr && !Chat()->IsWorking()) {
        static_cast<void>(TellReversal(
            entry, args_.tools.Reversal().Redo(changes->edits.View(), CommandOrigin::User), true));
    }
}

AgentFileState AssistantPanel::FileState(uint64 entry, usize file) const noexcept {
    const AgentChatEntry* const changes = ChangesOf(entry);
    return changes != nullptr && file < changes->files.Size()
               ? ReadAgentFileState(platform::PhysicalFileSystem(), allocator_,
                                    changes->files[file], ProjectFolder())
               : AgentFileState::NotKept;
}

void AssistantPanel::RevertFile(uint64 entry, usize file, bool reapplies) noexcept {
    const AgentChatEntry* const changes = ChangesOf(entry);
    if (changes == nullptr || file >= changes->files.Size() || Chat()->IsWorking()) {
        return;
    }

    static_cast<void>(PutFile(*changes, file, reapplies));
    // 접기를 그대로 다시 주어 이 카드를 고치게 한다.
    Chat()->SetFold(entry, changes->fold);
}

void AssistantPanel::UndoAll(uint64 entry) noexcept {
    if (const AgentChatEntry* const changes = ChangesOf(entry);
        changes != nullptr && !Chat()->IsWorking()) {
        static_cast<void>(TakeBack(*changes));
        Chat()->SetFold(entry, changes->fold);
    }
}

bool AssistantPanel::TakeBack(const AgentChatEntry& changes) noexcept {
    AgentChangeSummary summary(allocator_);
    if (!summary.Build(changes.edits.View())) {
        return false;
    }

    if (summary.LineCount() > 0) {
        const AgentReversalBlock block =
            args_.tools.Reversal().Judge(changes.edits.View(), summary);
        const bool undoes = summary.Count(AgentChangeState::Applied) > 0;
        if (block != AgentReversalBlock::None ||
            (undoes && !TellReversal(changes.number,
                                     args_.tools.Reversal().Undo(changes.edits.View(), {},
                                                                 CommandOrigin::User),
                                     false))) {
            return false;
        }
    }

    // 하나를 쓰지 못해도 나머지는 되돌린다. 못 한 것은 PutFile이 알린다.
    bool all = true;
    for (usize index = 0; index < changes.files.Size(); ++index) {
        if (FileState(changes.number, index) == AgentFileState::Applied) {
            all = PutFile(changes, index, false) && all;
        }
    }

    return all;
}

bool AssistantPanel::PutFile(const AgentChatEntry& changes, usize file, bool reapplies) noexcept {
    const AgentChatFileChange& change = changes.files[file];
    bool isDone = false;
    const auto done = RevertAgentFile(platform::PhysicalFileSystem(), allocator_, change,
                                      ProjectFolder(), reapplies);
    const Text name = Text::FromValue(AgentPathName(change.path.View()));
    if (!done) {
        Log::Warning(LogEditorAgent, "'{Path}' could not be written ({Error})", change.path.View(),
                     ErrorCodeName(done.Error()));
        navigator_.Tell(Text::Format(
            Loc("EditorAgent.Changes.FileFailed", "{File} could not be written. It is unchanged."),
            {{"File", name}}));
    } else if (done.Value() != (reapplies ? AgentFileState::Applied : AgentFileState::Reverted)) {
        navigator_.Tell(
            Text::Format(Loc("EditorAgent.Changes.FileChanged",
                             "{File} was changed after this answer, so it was left as it is."),
                         {{"File", name}}));
    } else {
        StringBuilder<256> note(allocator_);
        note.Append(reapplies ? "The user applied again your change to "
                              : "The user reverted your change to ");
        note.Append(change.path.View());
        Chat()->Note(note.View());
        isDone = true;
    }

    return isDone;
}

void AssistantPanel::ShowObject(uint32 id) noexcept {
    navigator_.ShowObject(id);
}

void AssistantPanel::OpenFile(StringView path) noexcept {
    navigator_.OpenFile(path);
}

void AssistantPanel::OpenLink(StringView href) noexcept {
    navigator_.OpenLink(href);
}

bool AssistantPanel::LinkExists(StringView href) const noexcept {
    return navigator_.Exists(href);
}

uint64 AssistantPanel::LinksStamp() const noexcept {
    return HashCombine(
        args_.tools.ReversalStamp(),
        context_.assets != nullptr && context_.assets->IsOpen() ? context_.assets->Revision() : 0);
}

void AssistantPanel::SelectLinks(Span<const StringView> hrefs) noexcept {
    navigator_.SelectAll(hrefs);
}

void AssistantPanel::RefreshSoon() noexcept {
    dirty_ = true;
}

void AssistantPanel::Reconnect() noexcept {
    args_.library.Reconnect();
    dirty_ = true;
}

AgentChatEditorLink AssistantPanel::EditorLink() const noexcept {
    const AgentChatSession* const session = args_.library.Current();
    return session != nullptr ? args_.library.EditorLink(*session) : AgentChatEditorLink::None;
}

void AssistantPanel::OpenLog() noexcept {
    if (auto opened = args_.extensions.OpenPanel(ShellOutputLogPanelId); !opened) {
        Log::Warning(LogEditorAgent, "The Output Log could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

void AssistantPanel::OpenSettings() noexcept {
    OpenSettingsPage();
}

void AssistantPanel::WriteSignIn(StringBuilderBase& out) const noexcept {
    if (const AgentChatSession* const session = args_.library.Current();
        session != nullptr && session->Chat() != nullptr) {
        AgentChatSelection::WriteSignIn(session->Record().agent.View(),
                                        session->Record().command.View(),
                                        session->Chat()->ProgramShown(), out);
    }
}

void AssistantPanel::OpenSettingsPage() noexcept {
    // 설정 화면 모듈은 이 모듈 뒤에 실릴 수 있어 누를 때 찾는다.
    auto* const editor =
        context_.modules != nullptr
            ? context_.modules->Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName)
            : nullptr;
    const Result<void> shown =
        editor != nullptr && context_.settings != nullptr
            ? editor->ShowSection(*context_.settings, GeneratedType<AgentChatUserSettings>::Id())
            : Result<void>::Failure(ErrorCode::NotFound);
    if (!shown) {
        Log::Error(LogEditorAgent, "The settings of the Assistant could not be opened ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

// ---- 대화 목록 ----

void AssistantPanel::ShowChats(bool shows) noexcept {
    args_.preferences.SetShowsChats(shows);
    dirty_ = true;
    InvalidateLayout();
}

void AssistantPanel::NewChat() noexcept {
    if (Covers()) {
        ShowChats(false);
    }

    const AgentChat* const chat = Chat();
    if (chat == nullptr || !chat->Entries().IsEmpty() ||
        args_.library.Current()->Access() != AgentChatAccess::Open) {
        composer_->ForgetChat();
        args_.library.New();
    }

    composer_->Focus();
    dirty_ = true;
}

void AssistantPanel::OpenChat(StringView id) noexcept {
    AgentChatSession* const session = Find(id);
    if (session == nullptr) {
        return;
    }

    if (Covers()) {
        ShowChats(false);
    }

    if (session != args_.library.Current()) {
        composer_->ForgetChat();
        args_.library.Select(*session);
    }

    composer_->Focus();
    dirty_ = true;
}

void AssistantPanel::TellUnsaved() noexcept {
    navigator_.Tell(Loc("EditorAgent.Tell.Unsaved",
                        "The chats could not be saved. They are kept until the editor closes. See "
                        "the output log for the reason."));
}

void AssistantPanel::TellIfKept(bool changed) noexcept {
    if (!changed) {
        navigator_.Tell(Loc("EditorAgent.Tell.OtherEditor",
                            "Another editor is using this chat. Nothing was changed."));
    }

    dirty_ = true;
}

void AssistantPanel::RenameChat(StringView id, StringView title) noexcept {
    if (AgentChatSession* const session = Find(id); session != nullptr) {
        TellIfKept(args_.library.Rename(*session, title));
    }
}

void AssistantPanel::PinChat(StringView id, bool pinned) noexcept {
    if (AgentChatSession* const session = Find(id); session != nullptr) {
        TellIfKept(args_.library.SetPinned(*session, pinned));
    }
}

void AssistantPanel::FindInChat(StringView id) noexcept {
    OpenChat(id);
    if (ui::Application* const application = ui::Application::Find(*this)) {
        OpenFind(application->LastInputUser());
    }
}

void AssistantPanel::CopyChat(StringView id) noexcept {
    AgentChatSession* const session = Find(id);
    if (session == nullptr || !session->Open() || session->Chat() == nullptr) {
        return;
    }

    StringBuilder<4096> text(allocator_);
    WriteAgentChatMarkdown(*session->Chat(), session->Record().agent.View(), text);
    Copy(text.View());
}

void AssistantPanel::DeleteChat(StringView id) noexcept {
    const AgentChatSession* const session = Find(id);
    auto kept = SharedPtr<String>::TryMake(allocator_, allocator_);
    if (session == nullptr || !kept || !kept.Value()->TryAssign(id)) {
        return;
    }

    Ask(Loc("EditorAgent.Delete.Title", "Delete Chat"),
        Text::Format(Loc("EditorAgent.Delete.Message",
                         "Delete \"{Title}\"? This cannot be undone.\n\nChanges the agent made to "
                         "the project stay. {Agent} may keep its own record of the chat."),
                     {{"Title", AssistantText::ChatTitle(*session)},
                      {"Agent", Text::FromValue(session->Record().agent.View())}}),
        Delegate<void()>::CreateLambda([this, kept = Move(kept.Value())]() noexcept {
            AgentChatSession* const deleted = Find(kept->View());
            if (deleted == nullptr) {
                return;
            }

            if (deleted == args_.library.Current()) {
                composer_->ForgetChat();
            }

            TellIfKept(args_.library.Delete(*deleted));
        }));
}

void AssistantPanel::ChooseAgent(usize index) noexcept {
    if (Covers()) {
        ShowChats(false);
    }

    // 다음 프레임에 서비스가 그 에이전트의 새 대화를 연다.
    composer_->ForgetChat();
    args_.agents.Choose(index);
    dirty_ = true;
}

bool AssistantPanel::FindProgram(usize index, String& program) const noexcept {
    return index < args_.agents.Agents().Size() &&
           args_.service.FindProgram(args_.agents.Agents()[index], program);
}

void AssistantPanel::OpenAgentSettings() noexcept {
    OpenSettingsPage();
}

void AssistantPanel::RefreshChats() noexcept {
    dirty_ = true;
}

// ---- 입력 칸 ----

void AssistantPanel::Submit() noexcept {
    AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return;
    }

    AgentChatWaiting& draft = chat->Draft();
    if (draft.text.View().TrimAscii().IsEmpty() && draft.attachments.IsEmpty()) {
        return;
    }

    dirty_ = true;
    DropRepeatedSelection();
    // 보내지 못하면 쓰던 것이 그대로 남아야 하므로 복사해서 보낸다.
    Array<AgentChatAttachment> all(allocator_);
    sendsWhenReady_ = !CloneAll(selection_.View(), allocator_, all) ||
                      !CloneAll(draft.attachments.View(), allocator_, all) ||
                      !args_.library.Send(draft.text.View(), Move(all));
    if (sendsWhenReady_) {
        return;
    }

    draft.text.Clear();
    draft.attachments.Clear();
    RestoreRepeatedSelection();
    composer_->ReadDraft();
    transcript_->Follow();
}

void AssistantPanel::StopWork() noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        chat->Stop();
    }
}

void AssistantPanel::DraftChanged(StringView text) noexcept {
    AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return;
    }

    if (!chat->Draft().text.TryAssign(text)) {
        Log::Warning(LogEditorAgent, "The message could not be kept (out of memory)");
    }

    // 앞 대화를 이어 쓰기 시작했다. 보낼 때쯤 준비되어 있게 한다.
    if (!warmed_ && !text.IsEmpty()) {
        WarmUp();
    }

    dirty_ = true;
}

void AssistantPanel::ChooseOption(StringView option, StringView value) noexcept {
    AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return;
    }

    if (option != AgentChatMode::Option || value != AgentChatMode::Bypass) {
        static_cast<void>(chat->Choose(option, value));
        return;
    }

    Ask(Loc("EditorAgent.Bypass.Title", "Bypass Permissions"),
        Loc("EditorAgent.Bypass.Message",
            "The agent will run any command, change any file and use the network without asking. "
            "Use this only for work you can throw away.\n\nIt lasts until you change the mode, "
            "start a new chat or close the editor. Continue?"),
        Delegate<void()>::CreateLambda([this]() noexcept {
            if (AgentChat* const asked = Chat(); asked != nullptr) {
                static_cast<void>(asked->Choose(AgentChatMode::Option, AgentChatMode::Bypass));
            }
        }));
}

Array<AgentChatAttachment>* AssistantPanel::AttachedOrNew() noexcept {
    if (Attached() == nullptr) {
        composer_->ForgetChat();
        args_.library.New();
    }

    return Attached();
}

void AssistantPanel::AttachSelection(Array<AgentChatAttachment>& attached) noexcept {
    // 아직 읽지 않은 선택이면 다음 Refresh가 다시 붙인다.
    ReadSelection();
    attachments_.AddSelection(attached);
    // 저절로 붙은 것과 두 번 보내지 않는다.
    DropRepeatedSelection();
    dirty_ = true;
}

void AssistantPanel::AskAboutSelection() noexcept {
    if (Array<AgentChatAttachment>* const attached = AttachedOrNew(); attached != nullptr) {
        AttachSelection(*attached);
        composer_->Focus();
    }
}

void AssistantPanel::AskAboutAssets(Span<const AssetId> assets) noexcept {
    if (Array<AgentChatAttachment>* const attached = AttachedOrNew(); attached != nullptr) {
        for (const AssetId asset : assets) {
            static_cast<void>(attachments_.AddAsset(asset, *attached));
        }

        dirty_ = true;
        composer_->Focus();
    }
}

void AssistantPanel::AskAboutLog(StringView lines) noexcept {
    if (Array<AgentChatAttachment>* const attached = AttachedOrNew(); attached != nullptr) {
        static_cast<void>(attachments_.AddLogLines(lines, *attached));
        dirty_ = true;
        composer_->Focus();
    }
}

void AssistantPanel::AskAbout(const ElementHelpSubject& subject) noexcept {
    Array<AgentChatAttachment> about(allocator_);
    String question(allocator_);
    if (!attachments_.AddElement(subject, about) ||
        !ResolveDisplayText(Text::Format(Loc("EditorAgent.Help.Ask", "What is \"{Name}\"?"),
                                         {{"Name", Text::FromValue(about[0].name.View())}}),
                            question)) {
        return;
    }

    if (const AgentChat* const chat = Chat();
        chat == nullptr || !AsksOnlyAboutElements(*chat) ||
        args_.library.Current()->Access() != AgentChatAccess::Open) {
        composer_->ForgetChat();
        args_.library.New();
    }

    AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return;
    }

    dirty_ = true;
    Array<AgentChatAttachment> sent(allocator_);
    if (CloneAll(about.View(), allocator_, sent) &&
        args_.library.Send(question.View(), Move(sent))) {
        transcript_->Follow();
        return;
    }

    // 준비가 끝나면 이어서 보낼 수 있게 남긴다. 사용자가 쓰던 글이 있으면 그것이 먼저다.
    AgentChatWaiting& draft = chat->Draft();
    if (draft.text.IsEmpty() && draft.attachments.IsEmpty() &&
        draft.text.TryAssign(question.View())) {
        draft.attachments = Move(about);
        composer_->ReadDraft();
        sendsWhenReady_ = true;
    }
}

void AssistantPanel::AttachLog() noexcept {
    if (Array<AgentChatAttachment>* const attached = Attached();
        attached != nullptr && args_.log != nullptr) {
        static_cast<void>(attachments_.AddLog(*args_.log, *attached));
        dirty_ = true;
    }
}

Result<void> AssistantPanel::FillAttachMenu(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Loc("EditorAgent.Attach.Heading", "ATTACH"));
    menu.AddEntry(Loc("EditorAgent.Attach.File", "Image or File..."),
                  {.execute = Delegate<void()>::CreateRaw(this, &AssistantPanel::PickFiles),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return Attached() != nullptr; }),
                   .icon = assistant_icons::Attach,
                   .toolTip = Loc("EditorAgent.Attach.FileTip",
                                  "Let the agent look at a picture or read a file")});
    const Text problem = PictureProblem();
    menu.AddEntry(Loc("EditorAgent.Attach.Viewport", "Viewport Screenshot"),
                  {.execute = Delegate<void()>::CreateRaw(this, &AssistantPanel::AttachViewport),
                   .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
                       return PictureProblem().IsEmpty() &&
                              (args_.tools.IsTryoutRunning() ||
                               args_.extensions.ActiveViewportTarget() != ui::NoUiTexture);
                   }),
                   .icon = assistant_icons::Camera,
                   .toolTip = problem.IsEmpty()
                                  ? Loc("EditorAgent.Attach.ViewportTip",
                                        "Let the agent see what the viewport shows now")
                                  : problem.Clone()});
    menu.AddEntry(
        Loc("EditorAgent.Attach.Actors", "Selected Objects"),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (Array<AgentChatAttachment>* const attached = Attached(); attached != nullptr) {
                 AttachSelection(*attached);
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept {
             return Attached() != nullptr && context_.levels != nullptr &&
                    context_.levels->IsOpen() &&
                    !context_.levels->Document()->Selection().Elements().IsEmpty();
         }),
         .icon = assistant_icons::Object,
         .toolTip = Loc("EditorAgent.Attach.ActorsTip",
                        "Keep what is selected now, even if you select something else before "
                        "sending")});
    menu.AddEntry(Loc("EditorAgent.Attach.Log", "Output Log Errors"),
                  {.execute = Delegate<void()>::CreateRaw(this, &AssistantPanel::AttachLog),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return Attached() != nullptr && args_.log != nullptr; }),
                   .icon = assistant_icons::Failed,
                   .toolTip = Loc("EditorAgent.Attach.LogTip",
                                  "Attach the newest warnings and errors of the Output Log")});
    return Result<void>::Success();
}

void AssistantPanel::PickFiles() noexcept {
    if (files_ && files_->IsPending()) {
        return;
    }

    if (!files_) {
        files_ = parts_.Make<ImportFileDialog>(nullptr, nullptr);
        if (files_) {
            // 이 창이 먼저 사라지면 files_도 사라져 결과가 오지 않는다.
            files_->SetOnPicked(ImportFileDialog::PickedCallback::CreateLambda(
                [this](const Result<bool>& chosen, Span<const String> files) noexcept {
                    Array<AgentChatAttachment>* const attached = Attached();
                    if (!chosen || !chosen.Value() || attached == nullptr) {
                        return;
                    }

                    for (const String& file : files) {
                        AttachFile(file.View(), *attached);
                    }

                    dirty_ = true;
                    composer_->Focus();
                }));
        }
    }

    if (files_) {
        parts_.Check(ImportFileDialog::Open(
            files_, *this,
            {.title = Loc("EditorAgent.Attach.FileTitle", "Attach Files"), .multiple = true}));
    }

    if (auto opened = parts_.Take(); !opened) {
        Log::Warning(LogEditorAgent, "The file dialog could not be opened ({Error})",
                     ErrorCodeName(opened.Error()));
    }
}

void AssistantPanel::RemoveAttachment(usize index) noexcept {
    if (index < selection_.Size()) {
        static_cast<void>(selection_.TryRemoveAt(index));
    } else if (Array<AgentChatAttachment>* const attached = Attached();
               attached != nullptr && index - selection_.Size() < attached->Size()) {
        const usize at = index - selection_.Size();
        // 사용자가 뺀 것이므로 보낸 뒤에도 선택으로 돌아오지 않는다.
        AssistantAttachments::DropRepeated(repeated_, {&(*attached)[at], 1});
        static_cast<void>(attached->TryRemoveAt(at));
    }

    dirty_ = true;
}

Text AssistantPanel::PictureProblem() const noexcept {
    AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return Loc("EditorAgent.Picture.NoChat", "Start a chat first.");
    }

    if (!chat->TakesImages()) {
        return Loc("EditorAgent.Picture.NotTaken", "This agent cannot look at pictures.");
    }

    return AssistantAttachments::HasPictureRoom(chat->Draft().attachments.View())
               ? Text()
               : Text::Format(Loc("EditorAgent.Picture.TooMany",
                                  "A message can hold up to {Count} pictures."),
                              {{"Count", AssistantAttachments::MaxPictures}});
}

void AssistantPanel::AttachFile(StringView path, Array<AgentChatAttachment>& attached) noexcept {
    const Text problem = IsAgentPicturePath(path) ? PictureProblem() : Text();
    if (!attachments_.AddFile(path, problem.IsEmpty(), attached)) {
        navigator_.Tell(
            Text::Format(Loc("EditorAgent.Attach.FileFailed", "{File} could not be attached."),
                         {{"File", Text::FromValue(AgentPathName(path))}}));
    } else if (!problem.IsEmpty()) {
        // 경로로는 붙었다. 에이전트가 파일을 읽을 수 있다.
        navigator_.Tell(problem.Clone());
    }
}

bool AssistantPanel::CanPastePicture() const noexcept {
    return args_.hasClipboardImage != nullptr && args_.readClipboardImage != nullptr &&
           Chat() != nullptr && args_.hasClipboardImage();
}

void AssistantPanel::PastePicture() noexcept {
    Array<AgentChatAttachment>* const attached = Attached();
    if (attached == nullptr || !CanPastePicture()) {
        return;
    }

    if (Text problem = PictureProblem(); !problem.IsEmpty()) {
        navigator_.Tell(Move(problem));
        return;
    }

    Array<uint8> file(allocator_);
    if (auto read = args_.readClipboardImage(file);
        !read || !attachments_.AddPicture(file.View(), {}, *attached)) {
        Log::Warning(LogEditorAgent, "The picture on the clipboard could not be read ({Error})",
                     read ? "unsupported" : ErrorCodeName(read.Error()));
        navigator_.Tell(Loc("EditorAgent.Picture.PasteFailed",
                            "The picture on the clipboard could not be read."));
    }

    dirty_ = true;
}

void AssistantPanel::AttachViewport() noexcept {
    Array<AgentChatAttachment>* const attached = Attached();
    if (attached == nullptr) {
        return;
    }

    raster::RasterImage image(allocator_);
    const auto camera = args_.painter.ReadShown(image);
    StringBuilder<256> detail(allocator_);
    const bool isRunning = args_.tools.IsTryoutRunning();
    if (camera) {
        detail.Append(isRunning ? "picture of the running game, "
                                : "picture of the level viewport, ");
        WriteAgentView(camera.Value(),
                       IntVec2(static_cast<int32>(image.width), static_cast<int32>(image.height)),
                       detail);
    }

    if (!camera ||
        !attachments_.AddScreen(image, isRunning ? "Game" : "Viewport", detail.View(), *attached)) {
        Log::Warning(LogEditorAgent, "The viewport could not be captured ({Error})",
                     camera ? "encoding" : ErrorCodeName(camera.Error()));
        navigator_.Tell(
            Loc("EditorAgent.Picture.ViewportFailed", "The viewport could not be captured."));
    }

    dirty_ = true;
    composer_->Focus();
}

void AssistantPanel::EditWaiting(uint64 number) noexcept {
    AgentChat* const chat = Chat();
    AgentChatWaiting taken(allocator_);
    if (chat == nullptr || !chat->TakeWaiting(number, taken)) {
        return;
    }

    // 쓰던 글이 있으면 그 앞에 넣는다.
    AgentChatWaiting& draft = chat->Draft();
    if (!draft.text.IsEmpty()) {
        StringBuilder<512> both(allocator_);
        both.Append(taken.text.View()).Append("\n").Append(draft.text.View());
        parts_.Check(both.Status());
        parts_.Check(taken.text.TryAssign(both.View()));
    }

    parts_.Check(CloneAll(draft.attachments.View(), allocator_, taken.attachments));
    draft.text = Move(taken.text);
    draft.attachments = Move(taken.attachments);
    if (auto kept = parts_.Take(); !kept) {
        Log::Warning(LogEditorAgent, "The message could not be edited ({Error})",
                     ErrorCodeName(kept.Error()));
    }

    composer_->ReadDraft();
    composer_->Focus();
    dirty_ = true;
}

void AssistantPanel::RemoveWaiting(uint64 number) noexcept {
    if (AgentChat* const chat = Chat(); chat != nullptr) {
        AgentChatWaiting taken(allocator_);
        static_cast<void>(chat->TakeWaiting(number, taken));
    }
}

void AssistantPanel::SendWaiting() noexcept {
    if (AgentChatSession* const session = args_.library.Current(); session != nullptr) {
        args_.library.Continue(*session);
        dirty_ = true;
    }
}

void AssistantPanel::SearchMentions(StringView text, Array<AssistantMention>& out) noexcept {
    attachments_.Search(text, AssistantMentionList::MaxShown, out);
}

void AssistantPanel::AddMention(const AssistantMention& mention) noexcept {
    if (Array<AgentChatAttachment>* const attached = Attached(); attached != nullptr) {
        static_cast<void>(mention.kind == AgentChatAttachmentKind::Asset
                              ? attachments_.AddAsset(mention.path.View(), *attached)
                              : attachments_.AddActor(mention.actor, *attached));
        dirty_ = true;
    }
}

StringView AssistantPanel::SentMessage(usize back) const noexcept {
    const AgentChat* const chat = Chat();
    if (chat == nullptr) {
        return {};
    }

    const Span<const AgentChatEntry> entries = chat->Entries();
    for (usize index = entries.Size(); index-- > 0;) {
        if (entries[index].kind == AgentChatEntryKind::User && back-- == 0) {
            return entries[index].text.View();
        }
    }

    return {};
}

bool AssistantPanel::FocusRequest(uint32 user) noexcept {
    ui::Application* const application = ui::Application::Find(*this);
    const SharedPtr<ui::Element> button =
        request_ ? request_->FirstButton() : SharedPtr<ui::Element>();
    return button && application != nullptr &&
           static_cast<bool>(application->SetFocus(user, button));
}

} // namespace rocks::editor
