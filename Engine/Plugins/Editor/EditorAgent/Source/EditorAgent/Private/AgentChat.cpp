#include "AgentChat.h"

#include "AgentChatLevelEdits.h"
#include "AgentChatMode.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

constexpr StringView DroppedPicture = " (not sent; this program takes no pictures)\n";
// 저절로 정하는 제목의 길이다(글자 수).
constexpr usize TitleCodePoints = 40;

// 항목과 차례의 번호는 커지기만 한다. 긴 대화에서도 빨리 찾는다.
template <typename T>
const T* FindNumber(Span<const T> items, uint64 number) noexcept {
    usize low = 0;
    usize high = items.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (items[middle].number < number) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < items.Size() && items[low].number == number ? &items[low] : nullptr;
}

// 첫 줄을 제목으로 쓴다. 길면 자르고 말줄임표를 붙인다.
Result<void> WriteTitle(StringView text, String& out) noexcept {
    const usize end = text.Find("\n");
    const StringView line = (end == IndexNone ? text : text.SliceBytes(0, end)).TrimAscii();
    const auto cut = line.TryLeftCodePoints(TitleCodePoints);
    const StringView left = cut ? cut.Value() : line.LeftBytesAtCodePoint(TitleCodePoints);
    if (left.ByteCount() == line.ByteCount()) {
        return out.TryAssign(line);
    }

    StringBuilder<256> title(out.GetAllocator());
    title.Append(left.TrimAscii()).Append("…");
    return title.HasFailed() ? title.Status() : out.TryAssign(title.View());
}

// 할당 실패를 로그로 남긴다. 대화는 이어 간다.
bool Kept(const Result<void>& result, StringView what) noexcept {
    if (!result) {
        Log::Error(LogEditorAgent, "{What} could not be kept ({Error})", what,
                   ErrorCodeName(result.Error()));
    }

    return static_cast<bool>(result);
}

AgentChatGate GateOfMode(StringView mode) noexcept {
    if (mode == AgentChatMode::Manual) {
        return AgentChatGate::Ask;
    }

    // 다른 에이전트의 모드는 이름이 제각각이다.
    return mode.Contains("plan") || mode.Contains("read-only") || mode.Contains("readonly") ||
                   mode.Contains("read_only")
               ? AgentChatGate::ReadOnly
               : AgentChatGate::Edit;
}

const AgentChatOption* ModeIn(const Array<AgentChatOption>& options) noexcept {
    for (const AgentChatOption& option : options) {
        if (option.kind == AgentChatOptionKind::Mode) {
            return &option;
        }
    }

    return nullptr;
}

bool Offers(const AgentChatOption& option, StringView value) noexcept {
    for (const AgentChatChoice& choice : option.choices) {
        if (choice.value.View() == value) {
            return true;
        }
    }

    return false;
}

} // namespace

AgentChat::AgentChat(Allocator& allocator, AgentChatLink& link, Prepare&& prepare,
                     const AgentChatClock& clock) noexcept
    : allocator_(allocator), link_(link), prepare_(Move(prepare)), clock_(clock),
      claude_(allocator), acp_(allocator), dialect_(&claude_), turns_(allocator),
      entries_(allocator), requests_(allocator), asked_(allocator), waiting_(allocator),
      options_(allocator), wanted_(allocator), draft_(allocator), events_(allocator),
      signals_(allocator), session_(allocator), title_(allocator), directory_(allocator),
      programShown_(allocator), notes_(allocator), introduction_(allocator), edits_(allocator),
      choosing_(allocator), choosingValue_(allocator), planFrom_(allocator) {
}

AgentChat::~AgentChat() noexcept {
    link_.Stop();
}

void AgentChat::SetJournal(AgentChatJournal* journal) noexcept {
    journal_ = journal;
}

bool AgentChat::Post(const StringBuilderBase& lines, const Result<void>& written) noexcept {
    Result<void> sent = written ? lines.Status() : Result<void>::Failure(written.Error());
    if (sent && !lines.View().IsEmpty()) {
        sent = link_.Send(lines.View());
    }

    if (!sent) {
        Log::Error(LogEditorAgent, "The message to the agent could not be sent ({Error})",
                   ErrorCodeName(sent.Error()));
    }

    return static_cast<bool>(sent);
}

bool AgentChat::Send(StringView text, Array<AgentChatAttachment>&& attachments) noexcept {
    const StringView said = text.TrimAscii();
    if (said.IsEmpty() && attachments.IsEmpty()) {
        return false;
    }

    return IsWorking() ? Enqueue(said, Move(attachments)) : Begin(said, Move(attachments));
}

bool AgentChat::Enqueue(StringView text, Array<AgentChatAttachment>&& attachments) noexcept {
    if (!PutWaiting(text.TrimAscii(), Move(attachments), waiting_.Size())) {
        return false;
    }

    if (title_.IsEmpty()) {
        static_cast<void>(WriteTitle(text, title_));
        RecordInfo();
    }

    RecordWaiting();
    return true;
}

bool AgentChat::PutWaiting(StringView text, Array<AgentChatAttachment>&& attachments,
                           usize index) noexcept {
    AgentChatWaiting waiting(allocator_);
    waiting.number = ++lastNumber_;
    if (!Kept(waiting.text.TryAssign(text), "A message")) {
        return false;
    }

    waiting.attachments = Move(attachments);
    ++revision_;
    return Kept(waiting_.TryInsert(Move(waiting), index), "A message");
}

void AgentChat::RecordWaiting() noexcept {
    if (journal_ != nullptr) {
        journal_->OnWaiting(*this);
    }
}

void AgentChat::KeepWaiting() noexcept {
    heard_ = clock_.milliseconds();
    ++revision_;
}

void AgentChat::Report(AgentChatFault fault, StringView text) noexcept {
    static_cast<void>(Add(AgentChatEntryKind::Notice, text, fault));
    ++revision_;
    Record();
}

bool AgentChat::EndedByDecline() const noexcept {
    return declined_ && LastState() == AgentChatTurnState::Stopped;
}

bool AgentChat::SendWaiting() noexcept {
    if (IsWorking() || waiting_.IsEmpty()) {
        return false;
    }

    AgentChatWaiting next = Move(waiting_[0]);
    // 앞에서 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
    static_cast<void>(waiting_.TryRemoveAt(0));
    if (Begin(next.text.View(), Move(next.attachments))) {
        // 말을 기록한 뒤에 뺀다. 그 사이에 꺼지면 잃지 않고 둘 다 남는다.
        RecordWaiting();
        return true;
    }

    static_cast<void>(Kept(waiting_.TryInsert(Move(next), 0), "A message"));
    return false;
}

bool AgentChat::TakeWaiting(uint64 number, AgentChatWaiting& taken) noexcept {
    for (usize index = 0; index < waiting_.Size(); ++index) {
        if (waiting_[index].number == number) {
            taken = Move(waiting_[index]);
            static_cast<void>(waiting_.TryRemoveAt(index));
            ++revision_;
            RecordWaiting();
            return true;
        }
    }

    return false;
}

void AgentChat::Note(StringView line) noexcept {
    static_cast<void>(notes_.TryAppend(line) && notes_.TryAppend("\n"));
}

bool AgentChat::AddTurn() noexcept {
    AgentChatTurn turn;
    turn.number = ++lastNumber_;
    turn.started = clock_.milliseconds();
    turn.when = clock_.now();
    if (!Kept(turns_.TryPushBack(turn), "A turn")) {
        return false;
    }

    heard_ = turn.started;
    closed_ = false;
    declined_ = false;
    ++revision_;
    if (journal_ != nullptr) {
        journal_->OnTurn(*this, turn);
    }

    return true;
}

bool AgentChat::Begin(StringView text, Array<AgentChatAttachment>&& attachments) noexcept {
    ++revision_;
    if (!link_.IsRunning() && !StartProgram()) {
        return false;
    }

    if (!AddTurn()) {
        return false;
    }

    AgentChatEntry* said = Add(AgentChatEntryKind::User, text);
    if (said == nullptr) {
        EndTurn(AgentChatTurnState::Failed);
        return false;
    }

    said->attachments = Move(attachments);
    toSay_ = said->number;
    if (title_.IsEmpty()) {
        static_cast<void>(WriteTitle(text, title_));
        RecordInfo();
    }

    Record();
    TrySay();
    return true;
}

bool AgentChat::WriteContext(const AgentChatEntry& said, StringBuilderBase& out) noexcept {
    if (!introduction_.IsEmpty()) {
        out.Append("<instructions>\n").Append(introduction_.View()).Append("\n</instructions>\n");
    }

    bool any = !notes_.IsEmpty();
    for (const AgentChatAttachment& attachment : said.attachments) {
        any = any || !attachment.detail.IsEmpty();
    }

    if (!any) {
        return static_cast<bool>(out.Status());
    }

    out.Append("<context>\n").Append(notes_.View());
    for (const AgentChatAttachment& attachment : said.attachments) {
        if (!attachment.detail.IsEmpty()) {
            const bool dropped =
                attachment.kind == AgentChatAttachmentKind::Image && !TakesImages();
            out.Append(attachment.detail.View()).Append(dropped ? DroppedPicture : "\n");
        }
    }

    out.Append("</context>");
    for (const AgentChatAttachment& attachment : said.attachments) {
        if (!attachment.content.IsEmpty()) {
            out.Append("\n<file name=\"").Append(attachment.name.View()).Append("\">\n");
            out.Append(attachment.content.View()).Append("\n</file>");
        }
    }

    return static_cast<bool>(out.Status());
}

void AgentChat::TrySay() noexcept {
    if (toSay_ == 0 || !ready_ || !choosing_.IsEmpty()) {
        return;
    }

    const AgentChatEntry* said = Entry(toSay_);
    toSay_ = 0;
    // 프로그램이 뜨기 전에는 그림을 받는지 모른다.
    bool drops = false;
    for (usize index = 0; said != nullptr && index < said->attachments.Size(); ++index) {
        drops = drops ||
                (said->attachments[index].kind == AgentChatAttachmentKind::Image && !TakesImages());
    }

    StringBuilder<1024> context(allocator_);
    StringBuilder<4096> lines(allocator_);
    const bool told = said != nullptr && WriteContext(*said, context);
    const auto written =
        told ? dialect_->Say({.context = context.View(),
                              .text = said->text.View(),
                              .attachments = drops ? Span<const AgentChatAttachment>()
                                                   : said->attachments.View()},
                             lines)
             : Result<void>::Failure(ErrorCode::OutOfMemory);
    if (Post(lines, written)) {
        notes_.Clear();
        introduction_.Clear();
        if (drops) {
            static_cast<void>(Add(AgentChatEntryKind::Notice, {}, AgentChatFault::PicturesDropped));
        }

        return;
    }

    static_cast<void>(Add(AgentChatEntryKind::Notice, {}, AgentChatFault::Ended));
    EndNow();
}

bool AgentChat::WantsBypass() const noexcept {
    for (const Wanted& wanted : wanted_) {
        if (wanted.option.View() == AgentChatMode::Option) {
            return wanted.value.View() == AgentChatMode::Bypass;
        }
    }

    return false;
}

bool AgentChat::StartProgram() noexcept {
    AgentChatCommand command(allocator_);
    command.bypass = WantsBypass();
    problem_ = command.session.TryAssign(session_.View()) ? prepare_.Execute(command)
                                                          : AgentChatProblem::Failed;
    static_cast<void>(programShown_.TryAssign(command.shown.View()));
    const auto placed = directory_.TryAssign(command.directory.View());
    if (problem_ != AgentChatProblem::None) {
        return false;
    }

    started_ = false;
    ready_ = false;
    choosing_.Clear();
    for (Wanted& wanted : wanted_) {
        wanted.told = false;
    }

    dialect_ = &claude_;
    if (command.acp) {
        dialect_ = &acp_;
    }

    introduction_ = Move(command.introduction);
    if (auto started = placed ? link_.Start(command) : Result<void>::Failure(placed.Error());
        !started) {
        Log::Error(LogEditorAgent, "The agent program could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        problem_ = AgentChatProblem::Failed;
        return false;
    }

    StringBuilder<1024> lines(allocator_);
    const auto written = dialect_->Open(command, lines);
    if (!Post(lines, written)) {
        link_.Stop();
        problem_ = AgentChatProblem::Failed;
        return false;
    }

    return true;
}

void AgentChat::WarmUp() noexcept {
    if (!link_.IsRunning() && !IsWorking()) {
        static_cast<void>(StartProgram());
        ++revision_;
    }
}

void AgentChat::Stop() noexcept {
    if (!IsWorking()) {
        return;
    }

    closed_ = true;
    declined_ = false;
    if (!IsStopping()) {
        StringBuilder<512> lines(allocator_);
        if (toSay_ == 0 && dialect_->Cancel(lines) && Post(lines, Result<void>::Success())) {
            turns_.Last().state = AgentChatTurnState::Stopping;
            RecordWithdrawn();
            DropRequests();
            ++revision_;
            return;
        }
    }

    EndNow();
}

void AgentChat::EndNow() noexcept {
    link_.Stop();
    ready_ = false;
    choosing_.Clear();
    started_ = false;
    EndTurn(AgentChatTurnState::Stopped);
}

void AgentChat::ForgetSession() noexcept {
    EndNow();
    session_.Clear();
    options_.Clear();
    wanted_.Clear();
    optionsRevision_ = 0;
    contextUsed_ = 0;
    contextSize_ = 0;
    ++revision_;
}

void AgentChat::DropRequests() noexcept {
    requests_.Clear();
    // 답을 받은 쪽이 다시 물을 수 있으므로 먼저 비운다.
    Array<Asked> dropped = Move(asked_);
    asked_ = Array<Asked>(allocator_);
    for (Asked& asked : dropped) {
        asked.answered.Execute(AgentChatAnswerRole::Reject, StringView());
    }
}

void AgentChat::CloseText() noexcept {
    if (AgentChatEntry* open = FindEntry(openText_); open != nullptr) {
        open->ended = clock_.milliseconds();
        ++open->revision;
    }

    openText_ = 0;
}

void AgentChat::EndTurn(AgentChatTurnState state) noexcept {
    retrying_ = false;
    toSay_ = 0;
    ++revision_;
    if (!IsWorking()) {
        DropRequests();
        return;
    }

    CloseText();
    RecordWithdrawn();
    AgentChatTurn& turn = turns_.Last();
    turn.state = state;
    turn.ended = clock_.milliseconds();
    unseen_ = true;
    for (AgentChatEntry& entry : entries_) {
        if (entry.turn == turn.number && entry.tool && entry.tool->IsOpen()) {
            entry.tool->state = state == AgentChatTurnState::Completed
                                    ? AgentChatToolState::Unknown
                                    : AgentChatToolState::Cancelled;
            entry.tool->ended = turn.ended;
            ++entry.revision;
        }
    }

    DropRequests();
    AddChanges();
    Record();
    if (journal_ != nullptr) {
        journal_->OnTurn(*this, turn);
    }
}

void AgentChat::AddLevelEdit(AgentLevelEditRecord&& edit) noexcept {
    if (edit.transaction == 0 || !IsWorking()) {
        return;
    }

    static_cast<void>(Kept(edits_.TryPushBack(Move(edit)), "A level change"));
    ++revision_;
}

void AgentChat::AddToolPicture(StringView tool, Span<const uint8> png) noexcept {
    AgentChatEntry* shown = tool.IsEmpty() ? nullptr : FindTool(tool);
    for (usize index = 0; tool.IsEmpty() && shown == nullptr && index < entries_.Size(); ++index) {
        AgentChatEntry& entry = entries_[index];
        const bool waits = entry.tool && entry.tool->IsOpen() && entry.attachments.IsEmpty() &&
                           entry.tool->kind == AgentChatToolKind::Level &&
                           entry.tool->name.View() == "view";
        shown = waits ? &entry : nullptr;
    }

    if (shown == nullptr) {
        return;
    }

    AgentChatAttachment picture(allocator_);
    picture.kind = AgentChatAttachmentKind::Image;
    if (Kept(picture.image.TryAppend(png), "A picture") &&
        Kept(shown->attachments.TryPushBack(Move(picture)), "A picture")) {
        ++shown->revision;
        ++revision_;
    }
}

Result<void> AgentChat::CopyPicture(uint64 entry, usize index, Array<uint8>& out) const noexcept {
    const AgentChatEntry* const found = Entry(entry);
    if (found == nullptr || index >= found->attachments.Size() ||
        found->attachments[index].kind != AgentChatAttachmentKind::Image) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Array<uint8>& image = found->attachments[index].image;
    if (!image.IsEmpty()) {
        return out.TryAppend(image.View());
    }

    return journal_ != nullptr ? journal_->ReadPicture(entry, index, out)
                               : Result<void>::Failure(ErrorCode::NotFound);
}

bool AgentChat::DropPicture(uint64 entry, usize index) noexcept {
    if (entry == toSay_) {
        return false;
    }

    if (AgentChatEntry* const found = FindEntry(entry);
        found != nullptr && index < found->attachments.Size()) {
        found->attachments[index].image = Array<uint8>(allocator_);
    }

    return true;
}

Result<void> AgentChat::CopyLevelTransactions(uint64 world, Array<uint64>& out) const noexcept {
    Result<void> copied = Result<void>::Success();
    const auto copy = [&](Span<const AgentLevelEditRecord> edits) noexcept {
        for (const AgentLevelEditRecord& edit : edits) {
            if (copied && edit.world == world && edit.transaction != 0) {
                copied = out.TryPushBack(edit.transaction);
            }
        }
    };

    for (const AgentChatEntry& entry : entries_) {
        copy(entry.edits.View());
    }

    // 아직 끝나지 않은 차례의 것이다.
    copy(edits_.View());
    return copied;
}

void AgentChat::KeepFileContents() noexcept {
    usize bytes = 0;
    for (usize index = entries_.Size(); index > 0; --index) {
        for (AgentChatFileChange& file : entries_[index - 1].files) {
            bytes += file.ContentBytes();
            if (bytes > AgentChatFileChange::MaxChatBytes) {
                file.DropContent();
                ++entries_[index - 1].revision;
            }
        }
    }
}

void AgentChat::AddChanges() noexcept {
    const uint64 turn = turns_.Last().number;
    Array<AgentChatFileChange> files(allocator_);
    for (const AgentChatEntry& entry : entries_) {
        if (entry.turn != turn || !entry.tool || entry.tool->state != AgentChatToolState::Done) {
            continue;
        }

        for (const AgentChatFileChange& file : entry.tool->files) {
            auto copy = file.TryClone(allocator_);
            bool merged = false;
            for (usize index = files.Size(); copy && !merged && index > 0; --index) {
                merged = files[index - 1].TryMerge(copy.Value());
            }

            if (!merged) {
                static_cast<void>(Kept(copy ? files.TryPushBack(Move(copy.Value()))
                                            : Result<void>::Failure(copy.Error()),
                                       "A file change"));
            }
        }
    }

    for (AgentChatFileChange& file : files) {
        if (file.before.ByteCount() > AgentChatFileChange::MaxKeptBytes ||
            file.after.ByteCount() > AgentChatFileChange::MaxKeptBytes) {
            file.DropContent();
        }
    }

    Array<AgentLevelEditRecord> edits = Move(edits_);
    edits_ = Array<AgentLevelEditRecord>(allocator_);
    if (edits.IsEmpty() && files.IsEmpty()) {
        return;
    }

    if (AgentChatEntry* added = Add(AgentChatEntryKind::Changes, {}); added != nullptr) {
        added->edits = Move(edits);
        added->files = Move(files);
        KeepFileContents();
    }
}

void AgentChat::SetReverted(uint64 entry, bool reverted) noexcept {
    AgentChatEntry* found = FindEntry(entry);
    if (found == nullptr || found->reverted == reverted) {
        return;
    }

    found->reverted = reverted;
    ++found->revision;
    ++revision_;
    if (journal_ != nullptr) {
        journal_->OnEntry(*this, *found);
    }
}

void AgentChat::Update() noexcept {
    if (!link_.HasEvents()) {
        return;
    }

    heard_ = clock_.milliseconds();
    link_.Take(events_);
    for (const AgentChatLinkEvent& event : events_) {
        if (event.kind == AgentChatLinkEventKind::Ended) {
            EndProgram(event.text.View());
        } else if (!ReadLine(event.text.View())) {
            break;
        }
    }

    events_.Clear();
    Record();
}

bool AgentChat::ReadLine(StringView line) noexcept {
    signals_.Clear();
    StringBuilder<1024> lines(allocator_);
    if (auto read = dialect_->Read(line, signals_, lines); !read) {
        Log::Warning(LogEditorAgent, "A message from the agent could not be read ({Error})",
                     ErrorCodeName(read.Error()));
    }

    // 끝난 프로그램의 마지막 줄들에는 답할 수 없다.
    if (link_.IsRunning()) {
        static_cast<void>(Post(lines, Result<void>::Success()));
    }

    for (AgentChatSignal& signal : signals_) {
        const bool stopped = signal.kind == AgentChatSignalKind::Finished && signal.restart;
        Apply(signal);
        if (stopped) {
            return false;
        }
    }

    return true;
}

void AgentChat::EndProgram(StringView reason) noexcept {
    const bool started = started_;
    started_ = false;
    ready_ = false;
    choosing_.Clear();
    const bool stopping = IsStopping();
    if (!IsWorking()) {
        return;
    }

    if (!started && !session_.IsEmpty() && !stopping) {
        // 이어 갈 대화를 찾지 못했을 수 있다. 새 대화로 같은 말을 다시 한다.
        const uint64 turn = turns_.Last().number;
        uint64 said = 0;
        for (const AgentChatEntry& entry : entries_) {
            said =
                entry.turn == turn && entry.kind == AgentChatEntryKind::User ? entry.number : said;
        }

        Log::Warning(LogEditorAgent, "The agent could not continue the chat: {Reason}", reason);
        session_.Clear();
        static_cast<void>(Add(AgentChatEntryKind::Notice, {}, AgentChatFault::Forgot));
        if (said != 0 && StartProgram()) {
            toSay_ = said;
            return;
        }
    }

    // 그만하라는 말에 프로그램을 끝내는 에이전트도 있다.
    if (!stopping) {
        Log::Warning(LogEditorAgent, "The agent program ended before it answered: {Reason}",
                     reason);
        static_cast<void>(Add(AgentChatEntryKind::Notice, reason,
                              started ? AgentChatFault::Ended : AgentChatFault::NotStarted));
    }

    EndTurn(stopping ? AgentChatTurnState::Stopped : AgentChatTurnState::Failed);
}

uint64 AgentChat::SilentFor() const noexcept {
    // 사용자의 답을 기다리는 동안은 에이전트가 조용한 것이 아니다.
    const uint64 now = clock_.milliseconds();
    return IsWorking() && requests_.IsEmpty() && now > heard_ ? now - heard_ : 0;
}

bool AgentChat::TakesImages() const noexcept {
    return !ready_ || dialect_->TakesImages();
}

bool AgentChat::CanResume() const noexcept {
    return !ready_ || dialect_->CanResume();
}

void AgentChat::ClearProblem() noexcept {
    problem_ = AgentChatProblem::None;
    ++revision_;
}

void AgentChat::RecordDecision(const AgentChatRequest& request, AgentChatOutcome outcome,
                               StringView answer, StringView note) noexcept {
    auto made = UniquePtr<AgentChatDecision>::TryMake(allocator_, allocator_);
    if (!made) {
        static_cast<void>(Kept(Result<void>::Failure(made.Error()), "An answer"));
        return;
    }

    AgentChatDecision& decision = *made.Value();
    decision.kind = request.kind;
    decision.outcome = outcome;
    Result<void> kept = decision.answer.TryAssign(answer);
    kept = kept ? decision.note.TryAssign(note.TrimAscii()) : Move(kept);
    AgentChatEntry* entry = FindTool(request.tool.View());
    if (entry != nullptr && entry->tool->state == AgentChatToolState::Waiting &&
        outcome == AgentChatOutcome::Withdrawn) {
        entry->tool->state = AgentChatToolState::Cancelled;
        entry->tool->ended = clock_.milliseconds();
    }

    if (entry == nullptr) {
        CloseText();
        entry = Add(AgentChatEntryKind::Request, {});
        kept = kept ? decision.title.TryAssign(request.title.View()) : Move(kept);
        if (kept && request.kind != AgentChatRequestKind::Plan) {
            // 계획은 이미 대화에 있다.
            kept = decision.detail.TryAssign(request.detail.View());
        }

        // 물음은 이 뒤에 에이전트에게 답할 때도 쓴다.
        for (const AgentChatQuestion& question : request.questions) {
            AgentChatQuestion copy(allocator_);
            kept = kept ? copy.text.TryAssign(question.text.View()) : Move(kept);
            kept = kept ? copy.answer.TryAssign(question.answer.View()) : Move(kept);
            kept = kept ? decision.questions.TryPushBack(Move(copy)) : Move(kept);
        }
    }

    if (Kept(kept, "An answer") && entry != nullptr) {
        entry->decision = Move(made.Value());
        ++entry->revision;
    }
}

void AgentChat::RecordWithdrawn() noexcept {
    for (const AgentChatRequest& request : requests_) {
        RecordDecision(request, AgentChatOutcome::Withdrawn, {}, {});
    }
}

void AgentChat::Answer(uint64 number, usize answer, StringView note) noexcept {
    Respond(number, answer, note, true);
}

void AgentChat::Respond(uint64 number, usize answer, StringView note, bool byUser) noexcept {
    usize index = 0;
    while (index < requests_.Size() && requests_[index].number != number) {
        ++index;
    }

    if (index == requests_.Size()) {
        return;
    }

    ++revision_;
    AgentChatRequest request = Move(requests_[index]);
    // 범위가 맞으므로 실패하지 않는다.
    static_cast<void>(requests_.TryRemoveAt(index));
    const AgentChatAnswer* chosen =
        answer < request.answers.Size() ? &request.answers[answer] : nullptr;
    const AgentChatAnswerRole role = chosen != nullptr ? chosen->role : AgentChatAnswerRole::Reject;
    if (AgentChatEntry* tool = FindTool(request.tool.View());
        tool != nullptr && tool->tool->state == AgentChatToolState::Waiting) {
        tool->tool->state = role == AgentChatAnswerRole::Reject ? AgentChatToolState::Declined
                                                                : AgentChatToolState::Running;
        ++tool->revision;
    }

    if (byUser) {
        RecordDecision(request,
                       role == AgentChatAnswerRole::Reject        ? AgentChatOutcome::Declined
                       : role == AgentChatAnswerRole::AllowInChat ? AgentChatOutcome::AllowedInChat
                                                                  : AgentChatOutcome::Allowed,
                       chosen != nullptr ? chosen->name.View() : StringView(), note);
    }

    for (usize asked = 0; asked < asked_.Size(); ++asked) {
        if (asked_[asked].number == number) {
            Asked mine = Move(asked_[asked]);
            static_cast<void>(asked_.TryRemoveAt(asked));
            if (role == AgentChatAnswerRole::AllowInChat && IsClaude()) {
                static_cast<void>(Choose(AgentChatMode::Option, AgentChatMode::Level));
            } else if (role == AgentChatAnswerRole::AllowInChat) {
                static_cast<void>(Choose(AgentChatLevelEdits::Option, AgentChatLevelEdits::Allow));
            }

            mine.answered.Execute(role, note);
            return;
        }
    }

    StringView said = note;
    if (IsClaude() && role == AgentChatAnswerRole::AllowInChat &&
        request.kind == AgentChatRequestKind::FileEdit) {
        static_cast<void>(Choose(AgentChatMode::Option, AgentChatMode::Files));
    } else if (IsClaude() && request.kind == AgentChatRequestKind::Plan) {
        if (role != AgentChatAnswerRole::Reject) {
            // 문을 먼저 연다. 허락을 받은 에이전트가 바로 고치기 시작한다.
            static_cast<void>(Choose(AgentChatMode::Option, planFrom_.IsEmpty()
                                                                ? AgentChatMode::Level
                                                                : planFrom_.View()));
        } else if (note.IsEmpty()) {
            said = "The user wants to keep planning. Ask what they want to change in the plan.";
        }
    }

    StringBuilder<512> lines(allocator_);
    const auto written = dialect_->Answer(request, chosen, said, lines);
    static_cast<void>(Post(lines, written));
    heard_ = clock_.milliseconds();
    if (const StringView reason = note.TrimAscii();
        !IsClaude() && role == AgentChatAnswerRole::Reject && !reason.IsEmpty() &&
        PutWaiting(reason, Array<AgentChatAttachment>(allocator_), 0)) {
        // 규격의 답에는 까닭을 적을 자리가 없다. 다음 말로 간다.
        declined_ = true;
        RecordWaiting();
    }
}

void AgentChat::SetQuestionAnswer(uint64 number, usize question, StringView text) noexcept {
    for (AgentChatRequest& request : requests_) {
        if (request.number == number && question < request.questions.Size()) {
            static_cast<void>(
                Kept(request.questions[question].answer.TryAssign(text), "An answer"));
            ++revision_;
        }
    }
}

uint64 AgentChat::Ask(AgentChatRequest&& request, Answered&& answered) noexcept {
    const uint64 number = ++lastNumber_;
    request.number = number;
    if (AgentChatEntry* tool = FindTool(request.tool.View()); tool != nullptr) {
        tool->tool->state = AgentChatToolState::Waiting;
        ++tool->revision;
    }

    Asked asked;
    asked.number = number;
    asked.answered = Move(answered);
    if (!Kept(asked_.TryPushBack(Move(asked)), "A question")) {
        return 0;
    }

    if (!Kept(requests_.TryPushBack(Move(request)), "A question")) {
        static_cast<void>(asked_.TryPopBack());
        return 0;
    }

    ++revision_;
    return number;
}

void AgentChat::Withdraw(uint64 number) noexcept {
    for (usize index = 0; index < asked_.Size(); ++index) {
        if (asked_[index].number == number) {
            static_cast<void>(asked_.TryRemoveAt(index));
            break;
        }
    }

    for (usize index = 0; index < requests_.Size(); ++index) {
        if (requests_[index].number == number) {
            RecordDecision(requests_[index], AgentChatOutcome::Withdrawn, {}, {});
            static_cast<void>(requests_.TryRemoveAt(index));
            ++revision_;
            return;
        }
    }
}

void AgentChat::Want(StringView option, StringView value) noexcept {
    for (Wanted& wanted : wanted_) {
        if (wanted.option.View() == option) {
            static_cast<void>(Kept(wanted.value.TryAssign(value), "A choice"));
            wanted.told = false;
            return;
        }
    }

    Wanted wanted(allocator_);
    if (Kept(wanted.option.TryAssign(option), "A choice") &&
        Kept(wanted.value.TryAssign(value), "A choice")) {
        static_cast<void>(Kept(wanted_.TryPushBack(Move(wanted)), "A choice"));
    }
}

bool AgentChat::Choose(StringView option, StringView value) noexcept {
    const AgentChatOption* known = Option(option);
    const bool mode = option == AgentChatMode::Option && (known == nullptr || IsClaude());
    const bool bypass = value == AgentChatMode::Bypass;
    if (mode && bypass != WantsBypass()) {
        if (IsWorking()) {
            return false;
        }

        // 묻지 않는 모드는 띄울 때만 정할 수 있다.
        link_.Stop();
        ready_ = false;
        choosing_.Clear();
    }

    if (mode && value == AgentChatMode::Plan && known != nullptr &&
        known->current.View() != value) {
        // 묻지 않는 모드로는 프로그램을 다시 띄워야 돌아갈 수 있다. 계획을 허락한 차례에는 못 한다.
        static_cast<void>(planFrom_.TryAssign(known->current.View() == AgentChatMode::Bypass
                                                  ? AgentChatMode::Level
                                                  : known->current.View()));
    }

    Want(option, value);
    ++revision_;
    // 에디터의 선택은 에이전트의 답을 기다리지 않는다.
    if (ready_ && option != AgentChatLevelEdits::Option) {
        static_cast<void>(TellWanted());
        return true;
    }

    for (AgentChatOption& shown : options_) {
        if (shown.id.View() == option) {
            static_cast<void>(Kept(shown.current.TryAssign(value), "A choice"));
        }
    }

    RecordInfo();
    return true;
}

bool AgentChat::TellWanted() noexcept {
    if (!choosing_.IsEmpty() || !ready_) {
        return !choosing_.IsEmpty();
    }

    Wanted* next = nullptr;
    for (Wanted& wanted : wanted_) {
        const AgentChatOption* option = Option(wanted.option.View());
        if (wanted.told || option == nullptr || !Offers(*option, wanted.value.View()) ||
            option->current.View() == wanted.value.View()) {
            continue;
        }

        // 고를 수 있는 노력이 모델마다 다르므로 모델이 먼저다.
        if (next == nullptr || option->kind == AgentChatOptionKind::Model) {
            next = &wanted;
        }
    }

    if (next == nullptr) {
        DropUnoffered();
        return false;
    }

    next->told = true;
    if (!Kept(choosing_.TryAssign(next->option.View()), "A choice") ||
        !Kept(choosingValue_.TryAssign(next->value.View()), "A choice")) {
        choosing_.Clear();
        return false;
    }

    StringBuilder<512> lines(allocator_);
    const auto written = dialect_->Choose(choosing_.View(), choosingValue_.View(), lines);
    if (!Post(lines, written)) {
        choosing_.Clear();
        return false;
    }

    return true;
}

void AgentChat::DropUnoffered() noexcept {
    bool dropped = false;
    for (usize index = 0; index < wanted_.Size();) {
        const AgentChatOption* const option = Option(wanted_[index].option.View());
        // 이 모델에 없는 선택은 다른 모델에서 다시 쓸 수 있어 남긴다.
        if (option == nullptr || Offers(*option, wanted_[index].value.View())) {
            ++index;
            continue;
        }

        const Wanted lost = Move(wanted_[index]);
        // 범위가 맞으므로 실패하지 않는다.
        static_cast<void>(wanted_.TryRemoveAt(index));
        static_cast<void>(
            Add(AgentChatEntryKind::Notice, lost.value.View(), AgentChatFault::NotOffered));
        dropped = true;
    }

    if (dropped) {
        ++revision_;
        RecordInfo();
    }
}

bool AgentChat::IsChoosing(StringView option) const noexcept {
    return !choosing_.IsEmpty() && choosing_.View() == option;
}

void AgentChat::SetOptions(Array<AgentChatOption>&& options) noexcept {
    options_ = Move(options);
    for (const Wanted& wanted : wanted_) {
        for (AgentChatOption& option : options_) {
            if (option.id.View() == wanted.option.View() && Offers(option, wanted.value.View())) {
                if (option.id.View() == AgentChatMode::Option && planFrom_.IsEmpty() &&
                    wanted.value.View() == AgentChatMode::Plan) {
                    // 되살린 대화다. 계획을 허락하면 갈 모드는 목록의 것(설정의 기본값)이다.
                    static_cast<void>(planFrom_.TryAssign(option.current.View()));
                }

                static_cast<void>(Kept(option.current.TryAssign(wanted.value.View()), "A choice"));
            }
        }
    }

    ++revision_;
}

Result<void> AgentChat::CopyPicks(Array<AgentChatPick>& out) const noexcept {
    for (const Wanted& wanted : wanted_) {
        if (wanted.value.View() == AgentChatMode::Bypass) {
            continue;
        }

        AgentChatPick pick(allocator_);
        Result<void> copied = pick.option.TryAssign(wanted.option.View());
        if (copied) {
            copied = pick.value.TryAssign(wanted.value.View());
        }

        if (copied) {
            copied = out.TryPushBack(Move(pick));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

StringView AgentChat::WantedValue(StringView option) const noexcept {
    for (const Wanted& wanted : wanted_) {
        if (wanted.option.View() == option) {
            return wanted.value.View();
        }
    }

    return {};
}

void AgentChat::AddOwnOptions() noexcept {
    if (IsClaude()) {
        return;
    }

    const bool asks = WantedValue(AgentChatLevelEdits::Option) == AgentChatLevelEdits::Ask;
    static_cast<void>(
        Kept(AddAgentChatLevelEdits(asks ? AgentChatLevelEdits::Ask : AgentChatLevelEdits::Allow,
                                    options_),
             "A choice"));
}

AgentChatGate AgentChat::Gate() const noexcept {
    if (closed_) {
        return AgentChatGate::Closed;
    }

    const AgentChatOption* mode = ModeIn(options_);
    AgentChatGate gate = WantedValue(AgentChatLevelEdits::Option) == AgentChatLevelEdits::Ask
                             ? AgentChatGate::Ask
                             : AgentChatGate::Edit;
    if (mode != nullptr) {
        gate = StricterGate(gate, GateOfMode(mode->current.View()));
        if (IsChoosing(mode->id.View())) {
            // 바뀌기 전까지는 둘 가운데 엄한 쪽이다.
            gate = StricterGate(gate, GateOfMode(choosingValue_.View()));
        }
    }

    return gate;
}

const AgentChatOption* AgentChat::Option(StringView id) const noexcept {
    for (const AgentChatOption& option : options_) {
        if (option.id.View() == id) {
            return &option;
        }
    }

    return nullptr;
}

const AgentChatEntry* AgentChat::Entry(uint64 number) const noexcept {
    return FindNumber(entries_.View(), number);
}

AgentChatEntry* AgentChat::FindEntry(uint64 number) noexcept {
    return const_cast<AgentChatEntry*>(Entry(number));
}

AgentChatEntry* AgentChat::FindTool(StringView id) noexcept {
    for (usize index = entries_.Size(); !id.IsEmpty() && index > 0; --index) {
        AgentChatEntry& entry = entries_[index - 1];
        if (entry.tool && entry.tool->id.View() == id) {
            return &entry;
        }
    }

    return nullptr;
}

const AgentChatTurn* AgentChat::Turn(uint64 number) const noexcept {
    return FindNumber(turns_.View(), number);
}

void AgentChat::SetFold(uint64 entry, AgentChatFold fold) noexcept {
    if (AgentChatEntry* found = FindEntry(entry); found != nullptr) {
        found->fold = fold;
        ++found->revision;
        ++revision_;
        // 줄을 펼쳐 읽는 카드가 차례가 끝날 때 저절로 접히면 안 된다.
        while (found->tool && found != entries_.Data() && (found - 1)->tool) {
            --found;
        }

        if (found->tool && fold == AgentChatFold::Open && found->cardFold == AgentChatFold::Auto) {
            found->cardFold = AgentChatFold::Open;
            ++found->revision;
        }
    }
}

void AgentChat::SetCardFold(uint64 entry, AgentChatFold fold) noexcept {
    if (AgentChatEntry* found = FindEntry(entry); found != nullptr) {
        found->cardFold = fold;
        ++found->revision;
        ++revision_;
    }
}

void AgentChat::Rename(StringView title) noexcept {
    const StringView given = title.TrimAscii();
    titleByUser_ = !given.IsEmpty();
    if (titleByUser_) {
        static_cast<void>(Kept(title_.TryAssign(given), "The title"));
    } else {
        title_.Clear();
        for (const AgentChatEntry& entry : entries_) {
            if (entry.kind == AgentChatEntryKind::User) {
                static_cast<void>(Kept(WriteTitle(entry.text.View(), title_), "The title"));
                break;
            }
        }
    }

    ++revision_;
    RecordInfo();
}

void AgentChat::Restore(Array<AgentChatTurn>&& turns, Array<AgentChatEntry>&& entries,
                        StringView session, StringView title, bool titleByUser) noexcept {
    turns_ = Move(turns);
    entries_ = Move(entries);
    titleByUser_ = titleByUser;
    titleAsked_ = true;
    static_cast<void>(Kept(session_.TryAssign(session), "The chat ID"));
    static_cast<void>(Kept(title_.TryAssign(title), "The title"));
    for (AgentChatTurn& turn : turns_) {
        lastNumber_ = turn.number > lastNumber_ ? turn.number : lastNumber_;
        turn.state = turn.IsOpen() ? AgentChatTurnState::Interrupted : turn.state;
    }

    for (AgentChatEntry& entry : entries_) {
        lastNumber_ = entry.number > lastNumber_ ? entry.number : lastNumber_;
        entry.recorded = true;
        if (entry.tool && entry.tool->IsOpen()) {
            entry.tool->state = AgentChatToolState::Unknown;
        }
    }

    recorded_ = entries_.Size();
    ++revision_;
}

void AgentChat::RestoreWaiting(Array<AgentChatWaiting>&& waiting) noexcept {
    waiting_ = Move(waiting);
    for (AgentChatWaiting& each : waiting_) {
        each.number = ++lastNumber_;
    }

    ++revision_;
}

AgentChatEntry* AgentChat::Add(AgentChatEntryKind kind, StringView text,
                               AgentChatFault fault) noexcept {
    AgentChatEntry entry(allocator_);
    entry.kind = kind;
    entry.fault = fault;
    entry.number = ++lastNumber_;
    entry.turn = turns_.IsEmpty() ? 0 : turns_.Last().number;
    entry.started = clock_.milliseconds();
    entry.when = clock_.now();
    auto copied = entry.text.TryAssign(text);
    auto added = copied ? entries_.TryEmplaceBack(Move(entry))
                        : Result<AgentChatEntry*>::Failure(copied.Error());
    if (!added) {
        static_cast<void>(Kept(Result<void>::Failure(added.Error()), "A chat message"));
        return nullptr;
    }

    return added.Value();
}

void AgentChat::Record() noexcept {
    // 말하기 전의 알림(선택을 바꾸지 못했다 등)은 첫 차례를 적은 뒤에 적는다.
    if (journal_ == nullptr || turns_.IsEmpty()) {
        return;
    }

    const bool working = IsWorking();
    const uint64 openTurn = working ? turns_.Last().number : 0;
    for (usize index = recorded_; index < entries_.Size(); ++index) {
        AgentChatEntry& entry = entries_[index];
        const bool open = entry.number == openText_ || (entry.tool && entry.tool->IsOpen()) ||
                          (entry.kind == AgentChatEntryKind::Plan && entry.turn == openTurn);
        if (!entry.recorded && !open) {
            entry.recorded = true;
            journal_->OnEntry(*this, entry);
        }

        if (entry.recorded && index == recorded_) {
            ++recorded_;
        }
    }
}

void AgentChat::RecordInfo() noexcept {
    if (journal_ != nullptr) {
        journal_->OnInfo(*this);
    }
}

} // namespace rocks::editor
