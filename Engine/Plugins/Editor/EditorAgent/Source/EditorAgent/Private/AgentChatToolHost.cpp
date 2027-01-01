#include "AgentChatToolHost.h"

#include "AgentChatJson.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView StoppedReply =
    "The user stopped this turn. Do not call tools until they write again.";
constexpr StringView PlanReply = "Plan mode is on. Present the plan first.";
constexpr StringView NoRoomReply = "The editor is out of memory. Nothing was changed.";
constexpr StringView OtherLevelReply =
    "Another level opened while the user decided. Nothing was changed. Call state.";

bool AddAnswer(AgentChatRequest& request, Allocator& allocator, AgentChatAnswerRole role) noexcept {
    AgentChatAnswer answer(allocator);
    answer.role = role;
    return static_cast<bool>(request.answers.TryPushBack(Move(answer)));
}

} // namespace

AgentChatToolHost::AgentChatToolHost(Allocator& allocator, AgentTools& tools,
                                     AgentChatConnections& chats) noexcept
    : allocator_(allocator), tools_(tools), chats_(chats), held_(allocator), pictures_(allocator),
      finished_(allocator), known_(allocator) {
}

Span<const AgentTool> AgentChatToolHost::Tools() const noexcept {
    return tools_.Tools();
}

void AgentChatToolHost::WriteInstructions(uint64 connection, StringBuilderBase& out) noexcept {
    tools_.WriteInstructions(connection, out);
}

bool AgentChatToolHost::Identify(uint64 connection, StringView token) noexcept {
    return chats_.Connect(connection, token);
}

bool AgentChatToolHost::Admit(uint64 connection) noexcept {
    usize outside = 0;
    for (const uint64 known : known_) {
        if (known == connection) {
            return true;
        }

        outside += chats_.ChatOf(known) == nullptr ? 1 : 0;
    }

    if (chats_.ChatOf(connection) == nullptr && outside >= MaxOutsideConnections) {
        return false;
    }

    return static_cast<bool>(known_.TryPushBack(connection));
}

void AgentChatToolHost::Forget(uint64 connection) noexcept {
    for (usize index = 0; index < known_.Size(); ++index) {
        if (known_[index] == connection) {
            static_cast<void>(known_.TryRemoveAt(index));
            break;
        }
    }

    chats_.Disconnect(connection);
    tools_.Forget(connection);
}

AgentCallStatus AgentChatToolHost::Call(const AgentCall& call, StringBuilderBase& out) noexcept {
    const AgentTool* tool = AgentTools::FindTool(call.name);
    if (tool == nullptr) {
        return AgentCallStatus::UnknownTool;
    }

    AgentChat* chat = chats_.ChatOf(call.connection);
    const AgentChatGate gate = chat != nullptr ? chat->Gate() : AgentChatGate::Edit;
    if (gate == AgentChatGate::Closed) {
        static_cast<void>(out.TryAppend(StoppedReply));
        return AgentCallStatus::Failed;
    }

    if (tool->effect != AgentToolEffect::Changes) {
        return Run(call, out);
    }

    if (gate == AgentChatGate::ReadOnly) {
        static_cast<void>(out.TryAppend(PlanReply));
        return AgentCallStatus::Failed;
    }

    AgentChat* asks = gate == AgentChatGate::Ask ? chat : nullptr;
    if (chat == nullptr) {
        asks = chats_.PlanningChat();
    }

    // 사용자가 끄는 중에는 명령을 받을 수 없다. 손을 떼면 바로 한다.
    return asks != nullptr || tools_.IsUserEditing() ? Hold(call, asks, out) : Run(call, out);
}

AgentCall AgentChatToolHost::WithDone(const AgentCall& call, Array<uint64>& done) noexcept {
    AgentCall full = call;
    const AgentChat* chat = chats_.ChatOf(call.connection);
    // 자리를 얻지 못하면 이 연결이 한 것만 안다.
    if (chat != nullptr && chat->CopyLevelTransactions(tools_.WorldSerial(), done)) {
        full.done = done.View();
    }

    return full;
}

AgentCallStatus AgentChatToolHost::Run(const AgentCall& call, StringBuilderBase& out) noexcept {
    Array<uint64> done(allocator_);
    const AgentCallStatus status = tools_.Call(WithDone(call, done), out);
    if (AgentChat* chat = chats_.ChatOf(call.connection);
        chat != nullptr && tools_.LastEdit().transaction != 0) {
        chat->AddLevelEdit(Move(tools_.LastEdit()));
    }

    if (status == AgentCallStatus::Deferred) {
        KeepPicture(call);
    }

    return status;
}

void AgentChatToolHost::KeepPicture(const AgentCall& call) noexcept {
    Picture picture(allocator_);
    picture.connection = call.connection;
    picture.ticket = call.ticket;
    // 자리가 없으면 대화에는 보이지 않고 에이전트만 받는다.
    static_cast<void>(picture.toolUse.TryAssign(call.toolUse) &&
                      pictures_.TryPushBack(Move(picture)));
}

void AgentChatToolHost::ForgetPicture(uint64 ticket) noexcept {
    for (usize index = 0; index < pictures_.Size(); ++index) {
        if (pictures_[index].ticket == ticket) {
            static_cast<void>(pictures_.TryRemoveAt(index));
            return;
        }
    }
}

void AgentChatToolHost::ShowPicture(const AgentFinishedCall& call) noexcept {
    for (const Picture& picture : pictures_) {
        if (picture.ticket == call.ticket) {
            AgentChat* const chat = chats_.ChatOf(picture.connection);
            if (chat != nullptr && !call.image.IsEmpty()) {
                chat->AddToolPicture(picture.toolUse.View(), call.image.View());
            }

            break;
        }
    }

    ForgetPicture(call.ticket);
}

AgentCallStatus AgentChatToolHost::Hold(const AgentCall& call, AgentChat* chat,
                                        StringBuilderBase& out) noexcept {
    Held held(allocator_);
    held.connection = call.connection;
    held.ticket = call.ticket;
    held.world = tools_.WorldSerial();
    held.allowed = chat == nullptr;
    const bool copied =
        held.name.TryAssign(call.name) && held.toolUse.TryAssign(call.toolUse) &&
        (!call.arguments.IsValid() || AgentChatWriteExact(call.arguments, held.arguments)) &&
        held_.TryReserve(held_.Size() + 1);
    if (!copied || (chat != nullptr && !Ask(held, call, *chat))) {
        static_cast<void>(out.TryAppend(NoRoomReply));
        return AgentCallStatus::Failed;
    }

    // 자리를 미리 얻었으므로 실패하지 않는다.
    static_cast<void>(held_.TryPushBack(Move(held)));
    return AgentCallStatus::Deferred;
}

bool AgentChatToolHost::Ask(Held& held, const AgentCall& call, AgentChat& chat) noexcept {
    AgentChatRequest request(allocator_);
    request.kind = AgentChatRequestKind::Level;
    StringBuilder<512> lines(allocator_);
    Array<uint64> done(allocator_);
    tools_.Describe(WithDone(call, done), request.title, lines);
    // 이 대화의 에이전트가 아니면 이 대화의 모드를 바꿀 답을 주지 않는다.
    const bool own = chats_.ChatOf(call.connection) == &chat;
    if (lines.HasFailed() || !request.tool.TryAssign(call.toolUse) ||
        !request.detail.TryAssign(lines.View().TrimAscii()) ||
        !AddAnswer(request, allocator_, AgentChatAnswerRole::AllowOnce) ||
        (own && !AddAnswer(request, allocator_, AgentChatAnswerRole::AllowInChat)) ||
        !AddAnswer(request, allocator_, AgentChatAnswerRole::Reject)) {
        return false;
    }

    held.asked = &chat;
    held.request = chat.Ask(
        Move(request),
        AgentChat::Answered::CreateLambda(
            [this, ticket = call.ticket](AgentChatAnswerRole role, StringView note) noexcept {
                OnAnswered(ticket, role, note);
            }));
    return held.request != 0;
}

usize AgentChatToolHost::IndexOf(uint64 ticket) const noexcept {
    for (usize index = 0; index < held_.Size(); ++index) {
        if (held_[index].ticket == ticket) {
            return index;
        }
    }

    return IndexNone;
}

void AgentChatToolHost::OnAnswered(uint64 ticket, AgentChatAnswerRole role,
                                   StringView note) noexcept {
    const usize index = IndexOf(ticket);
    if (index == IndexNone) {
        return;
    }

    if (role != AgentChatAnswerRole::Reject) {
        held_[index].allowed = true;
        held_[index].asked = nullptr;
        return;
    }

    static_cast<void>(held_.TryRemoveAt(index));
    StringBuilder<256> reply(allocator_);
    reply.Append("The user declined this edit. Nothing was changed.");
    if (!note.TrimAscii().IsEmpty()) {
        reply.Append(" They said: ").Append(note.TrimAscii());
    }

    Finish(ticket, true, reply.View());
}

void AgentChatToolHost::Cancel(uint64 ticket) noexcept {
    const usize index = IndexOf(ticket);
    if (index == IndexNone) {
        ForgetPicture(ticket);
        tools_.Cancel(ticket);
        return;
    }

    const Held held = Move(held_[index]);
    static_cast<void>(held_.TryRemoveAt(index));
    if (held.asked != nullptr) {
        held.asked->Withdraw(held.request);
    }
}

void AgentChatToolHost::Update(uint64 now) noexcept {
    // 앞에서부터 한다. 에이전트가 부른 순서다.
    usize index = 0;
    while (index < held_.Size() && !tools_.IsUserEditing()) {
        if (!held_[index].allowed) {
            ++index;
            continue;
        }

        const Held held = Move(held_[index]);
        static_cast<void>(held_.TryRemoveAt(index));
        RunHeld(held);
    }

    const usize done = finished_.Size();
    tools_.UpdateViews(now, finished_);
    for (usize view = done; view < finished_.Size(); ++view) {
        ShowPicture(finished_[view]);
    }
}

void AgentChatToolHost::RunHeld(const Held& held) noexcept {
    // 기다리는 사이에 사정이 바뀌었을 수 있다.
    AgentChat* chat = chats_.ChatOf(held.connection);
    if (chat != nullptr && chat->Gate() == AgentChatGate::Closed) {
        Finish(held.ticket, true, StoppedReply);
        return;
    }

    if (held.world != tools_.WorldSerial()) {
        Finish(held.ticket, true, OtherLevelReply);
        return;
    }

    JsonDocument arguments(allocator_);
    if (!held.arguments.IsEmpty() && !arguments.Parse(held.arguments.View()).Succeeded()) {
        Finish(held.ticket, true, NoRoomReply);
        return;
    }

    StringBuilder<2048> out(allocator_);
    const AgentCallStatus status = Run({.connection = held.connection,
                                        .ticket = held.ticket,
                                        .name = held.name.View(),
                                        .arguments = arguments.Root(),
                                        .toolUse = held.toolUse.View()},
                                       out);
    Finish(held.ticket, status != AgentCallStatus::Done, out.View());
}

void AgentChatToolHost::Finish(uint64 ticket, bool failed, StringView text) noexcept {
    AgentFinishedCall call(allocator_);
    call.ticket = ticket;
    call.failed = failed;
    if (!call.text.TryAssign(text) || !finished_.TryPushBack(Move(call))) {
        Log::Error(LogEditorAgent, "The answer of a tool could not be kept ({Error})",
                   ErrorCodeName(ErrorCode::OutOfMemory));
    }
}

bool AgentChatToolHost::NeedsUpdate() const noexcept {
    if (!finished_.IsEmpty() || tools_.HasViews()) {
        return true;
    }

    // 사용자가 손을 떼면 그 입력이 프레임을 만든다.
    if (tools_.IsUserEditing()) {
        return false;
    }

    for (const Held& held : held_) {
        if (held.allowed) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
