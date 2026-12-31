#include "../Private/AgentChatLevelEdits.h"
#include "../Private/AgentChatLibrary.h"
#include "../Private/AgentChatMode.h"
#include "AgentChatScene.h"
#include "AgentTestFolder.h"

using namespace rocks;

// 여러 대화와 저장의 시험이다: 기록의 형식, 끊긴 기록, 한꺼번에 일하는 수, 두 에디터.
namespace agent_chat_library_tests_file {

using agent_chat_test::FakeLink;
using agent_chat_test::FakeTime;
using agent_chat_test::TestFolder;
using editor::AgentChat;
using editor::AgentChatAccess;
using editor::AgentChatAttachment;
using editor::AgentChatDisk;
using editor::AgentChatEntryKind;
using editor::AgentChatFault;
using editor::AgentChatLibrary;
using editor::AgentChatLog;
using editor::AgentChatMode;
using editor::AgentChatRecord;
using editor::AgentChatSession;
using editor::AgentChatStore;
using editor::AgentChatTurnState;

namespace {

// 시각이 갈수록 커지는 날짜다. 목록의 순서를 정한다.
DateTime NextDate() noexcept {
    static int64 seconds = 0;
    return DateTime::TryFromUnixSeconds(1'700'000'000 + ++seconds).Value();
}

// 에디터 하나다. 같은 폴더로 둘을 만들면 두 에디터가 된다.
struct Editor {
    Editor(TestFolder& folder, StringView command) noexcept
        : disk(allocator, platform::PhysicalFileSystem()), store(allocator, disk),
          library(allocator, store,
                  {editor::AgentChatSessionHooks::MakeLink::CreateRaw(this, &Editor::MakeLink),
                   editor::AgentChatSessionHooks::Prepare::CreateRaw(this, &Editor::Prepare),
                   editor::AgentChatClock{&FakeTime::Milliseconds, &NextDate}}) {
        CHECK(store.Open(folder.At("Assistant"), "C:/Game"));
        editor::AgentChatAgent agent(allocator);
        CHECK(agent.name.TryAssign("Agent") && agent.command.TryAssign(command));
        Array<editor::AgentChatAgent> agents(allocator);
        CHECK(agents.TryPushBack(Move(agent)));
        library.Load();
        library.SetAgents(agents.View());
        library.SetAgent(agents[0]);
    }

    Result<UniquePtr<editor::AgentChatLink>> MakeLink() noexcept {
        auto link = UniquePtr<FakeLink>::TryMake(allocator, allocator);
        if (!link) {
            return Result<UniquePtr<editor::AgentChatLink>>::Failure(link.Error());
        }

        last = link.Value().Get();
        return Result<UniquePtr<editor::AgentChatLink>>::Success(
            UniquePtr<editor::AgentChatLink>(Move(link.Value())));
    }

    editor::AgentChatProblem Prepare(const AgentChatRecord& record,
                                     editor::AgentChatCommand& command) noexcept {
        command.acp = !record.command.IsEmpty();
        CHECK(token.TryAssign(command.token.View()));
        CHECK(command.directory.TryAssign("C:/Game"));
        return editor::AgentChatProblem::None;
    }

    bool Send(StringView text) noexcept {
        return library.Send(text, Array<AgentChatAttachment>(allocator));
    }

    // 새 대화를 열어 말하고 그 프로그램을 돌려준다.
    FakeLink* Start(StringView text) noexcept {
        library.New();
        FakeLink* const link = last;
        CHECK(Send(text));
        return link;
    }

    // link의 프로그램이 준비되고 이번 차례에 답한다.
    void Answer(FakeLink& link, StringView session, StringView text) noexcept {
        // 에이전트가 레벨 도구에 이어진다.
        static_cast<void>(library.Connect(++connection, token.View()));
        Say(link, "{}", R"({"protocolVersion":1,"agentCapabilities":{"loadSession":true}})");
        StringBuilder<128> opened(allocator);
        opened.Append(R"({"sessionId":")").Append(session).Append("\"}");
        Say(link, "{}", opened.View());
        StringBuilder<256> said(allocator);
        said.Append(R"({"jsonrpc":"2.0","method":"session/update","params":{"update":)")
            .Append(R"({"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":")")
            .Append(text)
            .Append("\"}}}}");
        Say(link, said.View(), R"({"stopReason":"end_turn"})");
    }

    // line을 말하고 마지막 요청에 result로 답한다.
    void Say(FakeLink& link, StringView line, StringView result) noexcept {
        CHECK(link.Say(line));
        StringBuilder<256> reply(allocator);
        reply.Append(R"({"jsonrpc":"2.0","id":)").Append(link.LastText("\"id\":", ","));
        reply.Append(R"(,"result":)").Append(result).Append("}");
        CHECK(link.Say(reply.View()));
        library.Update();
    }

    // 마지막으로 보낸 Claude Code의 요청에 답한다.
    void ReplyToClaude(FakeLink& link, StringView body) noexcept {
        StringBuilder<512> line(allocator);
        line.Append(R"({"type":"control_response","response":{"subtype":"success","request_id":")")
            .Append(link.LastText("\"control_request\",\"request_id\":\"", "\""))
            .Append(R"(","response":)")
            .Append(body)
            .Append("}}");
        CHECK(link.Say(line.View()));
        library.Update();
    }

    // link의 Claude Code가 준비되고 이번 차례를 끝낸다.
    void AnswerAsClaude(FakeLink& link) noexcept {
        ReplyToClaude(link, agent_chat_test::ChatScene::Models);
        ReplyToClaude(link, R"({"applied":{"model":"big-1","effort":"high"}})");
        ReplyToClaude(link, "{}");
        CHECK(link.Say(R"({"type":"system","subtype":"init","session_id":"c1"})"));
        CHECK(link.Say(R"({"type":"result","subtype":"success","is_error":false})"));
        library.Update();
    }

    AgentChatSession* Titled(StringView title) noexcept {
        for (const UniquePtr<AgentChatSession>& chat : library.Chats()) {
            if (chat->Record().title.View() == title) {
                return chat.Get();
            }
        }

        return nullptr;
    }

    SystemAllocator allocator;
    FakeLink* last = nullptr;
    String token{allocator};
    uint64 connection = 100;
    AgentChatDisk disk;
    AgentChatStore store;
    AgentChatLibrary library;
};

// 레벨을 고칠지 묻는 것을 대화마다 고른다. 고른 대화의 제목은 "careful"이다.
void AsksPerChat(Editor& editor) noexcept {
    using rocks::editor::AgentChatGate;
    using rocks::editor::AgentChatLevelEdits;
    editor.library.New();
    AgentChatSession* const chat = editor.library.Current();
    REQUIRE(chat != nullptr && chat->Chat() != nullptr);
    // 에이전트가 고를 것을 알리지 않아도 처음부터 있다.
    REQUIRE(chat->Chat()->Option(AgentChatLevelEdits::Option) != nullptr);
    CHECK(chat->Chat()->Gate() == AgentChatGate::Edit);
    // 아직 말하지 않은 대화는 설정을 따른다.
    editor.library.SetDefaultMode(AgentChatMode::Manual);
    CHECK(chat->Chat()->Gate() == AgentChatGate::Ask);
    editor.library.SetDefaultMode(AgentChatMode::Level);
    CHECK(chat->Chat()->Gate() == AgentChatGate::Edit);

    REQUIRE(chat->Chat()->Choose(AgentChatLevelEdits::Option, AgentChatLevelEdits::Ask));
    FakeLink* const link = editor.last;
    REQUIRE(editor.Send("careful"));
    editor.Answer(*link, "s1", "done");
    CHECK(chat->Chat()->Gate() == AgentChatGate::Ask);
    // 새 대화는 앞 대화의 것을 이어받지 않는다.
    editor.library.New();
    REQUIRE(editor.library.Current() != chat);
    CHECK(editor.library.Current()->Chat()->Gate() == AgentChatGate::Edit);
}

} // namespace

TEST(AgentChatArchive_ReadsAnyCutLog) {
    SystemAllocator allocator;
    StringBuilder<1024> text(allocator);
    AgentChatRecord record(allocator);
    REQUIRE(record.agent.TryAssign("Agent"));
    REQUIRE(editor::WriteAgentChatHeader(record, text));
    editor::AgentChatTurn turn;
    turn.number = 1;
    REQUIRE(editor::WriteAgentChatTurn(turn, text));
    editor::AgentChatEntry entry(allocator);
    entry.number = 2;
    entry.turn = 1;
    REQUIRE(entry.text.TryAssign("한글 \"quoted\"\n"));
    REQUIRE(editor::WriteAgentChatEntry(entry, true, text));
    entry.number = 3;
    entry.kind = AgentChatEntryKind::Tool;
    auto tool = UniquePtr<editor::AgentChatTool>::TryMake(allocator, allocator);
    REQUIRE(tool);
    entry.tool = Move(tool.Value());
    REQUIRE(entry.tool->name.TryAssign("edit"));
    REQUIRE(editor::WriteAgentChatEntry(entry, true, text));
    turn.state = AgentChatTurnState::Completed;
    REQUIRE(editor::WriteAgentChatTurn(turn, text));

    const StringView whole = text.View();
    for (usize end = 0; end <= whole.ByteCount(); ++end) {
        AgentChatLog log(allocator);
        REQUIRE(editor::ReadAgentChatLog(whole.SliceBytes(0, end), log));
        CHECK(log.turns.Size() <= 1 && log.entries.Size() <= 2 && log.lost <= 1);
    }

    AgentChatLog log(allocator);
    REQUIRE(editor::ReadAgentChatLog(whole, log));
    REQUIRE(log.turns.Size() == 1 && log.entries.Size() == 2);
    CHECK(log.lost == 0 && log.turns[0].state == AgentChatTurnState::Completed);
    CHECK(log.entries[0].text.View() == "한글 \"quoted\"\n");
    REQUIRE(log.entries[1].tool);
    CHECK(log.entries[1].tool->name.View() == "edit");
}

TEST(AgentChatArchive_KeepsDecisions) {
    SystemAllocator allocator;
    StringBuilder<1024> text(allocator);
    editor::AgentChatEntry entry(allocator);
    entry.number = 2;
    entry.turn = 1;
    entry.kind = AgentChatEntryKind::Request;
    auto made = UniquePtr<editor::AgentChatDecision>::TryMake(allocator, allocator);
    REQUIRE(made);
    editor::AgentChatDecision& decision = *made.Value();
    decision.kind = editor::AgentChatRequestKind::Question;
    decision.outcome = editor::AgentChatOutcome::Declined;
    REQUIRE(decision.title.TryAssign("Door") && decision.detail.TryAssign("d") &&
            decision.answer.TryAssign("No") && decision.note.TryAssign("too big"));
    editor::AgentChatQuestion question(allocator);
    REQUIRE(question.text.TryAssign("Which side?") && question.answer.TryAssign("Left"));
    REQUIRE(decision.questions.TryPushBack(Move(question)));
    entry.decision = Move(made.Value());
    REQUIRE(editor::WriteAgentChatEntry(entry, true, text));
    entry.number = 3;
    entry.kind = AgentChatEntryKind::Notice;
    entry.fault = AgentChatFault::NotOffered;
    entry.decision = {};
    REQUIRE(editor::WriteAgentChatEntry(entry, true, text));

    AgentChatLog log(allocator);
    REQUIRE(editor::ReadAgentChatLog(text.View(), log));
    REQUIRE(log.lost == 0 && log.entries.Size() == 2 && log.entries[0].decision);
    const editor::AgentChatDecision& read = *log.entries[0].decision;
    CHECK(log.entries[0].kind == AgentChatEntryKind::Request);
    CHECK(read.kind == editor::AgentChatRequestKind::Question);
    CHECK(read.outcome == editor::AgentChatOutcome::Declined);
    CHECK(read.title.View() == "Door" && read.detail.View() == "d");
    CHECK(read.answer.View() == "No" && read.note.View() == "too big");
    REQUIRE(read.questions.Size() == 1);
    CHECK(read.questions[0].text.View() == "Which side?" &&
          read.questions[0].answer.View() == "Left");
    CHECK(log.entries[1].fault == AgentChatFault::NotOffered && !log.entries[1].decision);
}

TEST(AgentChatArchive_KeepsWaitingMessages) {
    SystemAllocator allocator;
    Array<editor::AgentChatWaiting> waiting(allocator);
    editor::AgentChatWaiting next(allocator);
    REQUIRE(next.text.TryAssign("한글 \"quoted\""));
    AgentChatAttachment picture(allocator);
    picture.kind = editor::AgentChatAttachmentKind::Image;
    REQUIRE(picture.name.TryAssign("Pasted"));
    constexpr uint8 Bytes[] = {0x89, 0, 0xFF, 7};
    REQUIRE(picture.image.TryAppend(Span<const uint8>(Bytes, 4)));
    REQUIRE(next.attachments.TryPushBack(Move(picture)));
    REQUIRE(waiting.TryPushBack(Move(next)));
    StringBuilder<512> text(allocator);
    REQUIRE(editor::WriteAgentChatWaiting(waiting.View(), text));

    Array<editor::AgentChatWaiting> read(allocator);
    REQUIRE(editor::ReadAgentChatWaiting(text.View(), read));
    REQUIRE(read.Size() == 1 && read[0].attachments.Size() == 1);
    CHECK(read[0].text.View() == "한글 \"quoted\"");
    const AgentChatAttachment& kept = read[0].attachments[0];
    CHECK(kept.kind == editor::AgentChatAttachmentKind::Image && kept.name.View() == "Pasted");
    REQUIRE(kept.image.Size() == 4);
    CHECK(kept.image[0] == 0x89 && kept.image[1] == 0 && kept.image[3] == 7);

    const auto damaged = editor::ReadAgentChatWaiting("{", read);
    CHECK(!damaged && damaged.Error() == ErrorCode::CorruptData);
}

TEST(AgentChatArchive_DoesNotTrustFiles) {
    CHECK(editor::IsAgentChatSessionId("0f3a-b_C"));
    CHECK(!editor::IsAgentChatSessionId("--dangerously-skip-permissions"));
    CHECK(!editor::IsAgentChatSessionId("a b") && !editor::IsAgentChatSessionId(""));
    CHECK(!editor::IsAgentChatId("..") && !editor::IsAgentChatId("a/b"));

    SystemAllocator allocator;
    AgentChatRecord record(allocator);
    REQUIRE(editor::ReadAgentChatRecord(
        R"({"version":1,"agent":"A","session":"-p","picks":[{"option":"mode","value":"bypass"},{"option":"mode","value":"manual"}]})",
        record));
    CHECK(record.session.IsEmpty());
    for (const editor::AgentChatPick& pick : record.picks) {
        CHECK(pick.value.View() != AgentChatMode::Bypass);
    }

    const auto newer = editor::ReadAgentChatRecord(R"({"version":99})", record);
    CHECK(!newer && newer.Error() == ErrorCode::Unsupported);
    CHECK(!editor::ReadAgentChatRecord("{", record));
}

TEST(AgentChatLibrary_KeepsChatsOnDisk) {
    TestFolder folder("library-keeps");
    REQUIRE(folder.made);
    {
        Editor first(folder, "agent --acp");
        // 말하지 않은 대화는 남지 않는다.
        FakeLink* const link = first.Start("build a tower");
        first.Answer(*link, "s1", "Built a crooked tower");
        REQUIRE(first.library.Rename(*first.library.Current(), "Tower"));
        first.library.New();
    }

    Editor second(folder, "agent --acp");
    REQUIRE(second.library.Chats().Size() == 2);
    AgentChatSession* const tower = second.Titled("Tower");
    REQUIRE(tower != nullptr);
    CHECK(tower->Record().session.View() == "s1" && tower->Access() == AgentChatAccess::Open);
    // 열지 않은 대화의 내용에서도 찾는다.
    second.library.SetSearch("crooked");
    CHECK(!second.library.Matches(*tower) && second.library.NeedsUpdate());
    second.library.Update();
    CHECK(second.library.Matches(*tower));
    second.library.SetSearch({});

    second.library.Select(*tower);
    REQUIRE(tower->Chat() != nullptr);
    CHECK(tower->Chat()->Turns()[0].state == AgentChatTurnState::Completed);
    CHECK(tower->Chat()->Entries()[1].text.View() == "Built a crooked tower");
    FakeLink* const link = second.last;
    REQUIRE(second.Send("higher"));
    second.Say(*link, "{}", R"({"protocolVersion":1,"agentCapabilities":{"loadSession":true}})");
    CHECK(link->sent.View().Contains(R"("sessionId":"s1")"));

    REQUIRE(second.library.Delete(*tower));
    CHECK(second.Titled("Tower") == nullptr && second.library.Current() != nullptr);
    second.disk.Flush();
    Editor third(folder, "agent --acp");
    CHECK(third.Titled("Tower") == nullptr);
}

// 그림은 디스크에 다 적힌 뒤 메모리에서 내려간다. 그림이 많은 대화가 메모리를 채우지 않는다.
TEST(AgentChatLibrary_DropsPicturesOnDisk) {
    TestFolder folder("library-pictures");
    REQUIRE(folder.made);
    SystemAllocator allocator;
    constexpr uint8 Png[] = {0x89, 0, 0xFF, 7};
    const auto send = [&](Editor& editor) noexcept {
        AgentChatAttachment picture(allocator);
        picture.kind = editor::AgentChatAttachmentKind::Image;
        Array<AgentChatAttachment> attached(allocator);
        return picture.image.TryAppend(Span<const uint8>(Png, 4)) &&
               attached.TryPushBack(Move(picture)) && editor.library.Send("look", Move(attached));
    };
    const auto isWhole = [&](const AgentChat& chat) noexcept {
        Array<uint8> read(allocator);
        return chat.CopyPicture(chat.Entries()[0].number, 0, read) && read.Size() == 4 &&
               read[0] == 0x89 && read[1] == 0 && read[2] == 0xFF && read[3] == 7;
    };
    const auto isHeld = [](const AgentChat& chat) noexcept {
        return !chat.Entries()[0].attachments[0].image.IsEmpty();
    };

    {
        Editor first(folder, "agent --acp");
        first.library.New();
        FakeLink* const link = first.last;
        REQUIRE(send(first));
        const AgentChat& chat = *first.library.Current()->Chat();
        // 아직 보내지 않은 말의 그림은 적혔어도 남는다.
        first.disk.Flush();
        first.library.Update();
        CHECK(isHeld(chat) && isWhole(chat));
        const uint64 revision = chat.Entries()[0].revision;
        first.Answer(*link, "s1", "Seen");
        CHECK(!isHeld(chat) && isWhole(chat));
        // 보이는 것은 그대로이므로 다시 그리지 않는다.
        CHECK(chat.Entries()[0].revision == revision);
        Array<uint8> none(allocator);
        CHECK(!chat.CopyPicture(chat.Entries()[0].number, 1, none));
        CHECK(!chat.CopyPicture(chat.Entries()[1].number, 0, none));
        REQUIRE(first.library.Rename(*first.library.Current(), "Look"));
        first.disk.Flush();
    }

    Editor second(folder, "agent --acp");
    AgentChatSession* const look = second.Titled("Look");
    REQUIRE(look != nullptr);
    second.library.Select(*look);
    REQUIRE(look->Chat() != nullptr && look->Chat()->Entries()[0].attachments.Size() == 1);
    CHECK(!isHeld(*look->Chat()) && isWhole(*look->Chat()));

    // 적지 못한 그림은 메모리에 남는다. 폴더의 자리에 파일이 있어 만들지 못한다.
    second.library.New();
    FakeLink* const link = second.last;
    AgentChatSession* const blocked = second.library.Current();
    StringBuilder<512> images(allocator);
    images.Append(second.store.ProjectFolder())
        .Append("/")
        .Append(blocked->Record().id.View())
        .Append("/images");
    const StringView root = folder.At("");
    REQUIRE(images.View().StartsWith(root));
    String relative(allocator);
    REQUIRE(relative.TryAssign(
        images.View().SliceBytes(root.ByteCount(), images.View().ByteCount() - root.ByteCount())));
    REQUIRE(folder.Write(relative.View(), "in the way"));
    REQUIRE(send(second));
    second.disk.Flush();
    second.Answer(*link, "s2", "Seen");
    CHECK(isHeld(*blocked->Chat()) && isWhole(*blocked->Chat()));
}

TEST(AgentChatLibrary_ReopensBypassInTheDefaultMode) {
    TestFolder folder("library-bypass");
    REQUIRE(folder.made);
    {
        Editor first(folder, "");
        AgentChat* const chat = first.library.Current()->Chat();
        REQUIRE(chat != nullptr && chat->Choose(AgentChatMode::Option, AgentChatMode::Bypass));
        FakeLink* const link = first.last;
        REQUIRE(first.Send("break things"));
        first.AnswerAsClaude(*link);
        REQUIRE(!chat->IsWorking());
        REQUIRE(chat->Option(AgentChatMode::Option) != nullptr);
        CHECK(chat->Option(AgentChatMode::Option)->current.View() == AgentChatMode::Bypass);
    }

    Editor second(folder, "");
    second.library.SetDefaultMode(AgentChatMode::Manual);
    const auto shows = [](AgentChatSession* session, StringView mode) noexcept {
        const editor::AgentChatOption* const option =
            session != nullptr && session->Chat() != nullptr
                ? session->Chat()->Option(AgentChatMode::Option)
                : nullptr;
        return option != nullptr && option->current.View() == mode;
    };
    AgentChatSession* const old = second.Titled("break things");
    REQUIRE(old != nullptr);
    second.library.Select(*old);
    // 보이는 모드와 문이 같다.
    CHECK(shows(old, AgentChatMode::Manual));
    CHECK(old->Chat()->Gate() == editor::AgentChatGate::Ask);
    // 고른 모드가 있으면 그것이 먼저다. 다른 대화의 것은 따라오지 않는다.
    REQUIRE(old->Chat()->Choose(AgentChatMode::Option, AgentChatMode::Plan));
    second.library.New();
    CHECK(shows(second.library.Current(), AgentChatMode::Manual));
    second.disk.Flush();

    Editor third(folder, "");
    AgentChatSession* const again = third.Titled("break things");
    REQUIRE(again != nullptr);
    third.library.Select(*again);
    CHECK(shows(again, AgentChatMode::Plan));
}

TEST(AgentChatLibrary_StartsOnlyClaudeEarly) {
    TestFolder folder("library-early");
    REQUIRE(folder.made);
    Editor other(folder, "agent --acp");
    other.library.WarmUp();
    CHECK(other.last->starts == 0);
    // 사용자가 다시 해 보라고 하면 띄운다.
    other.library.StartProgram();
    CHECK(other.last->starts == 1);
    Editor claude(folder, "");
    claude.library.WarmUp();
    CHECK(claude.last->starts == 1);
}

TEST(AgentChatLibrary_TwoEditorsShareChats) {
    TestFolder folder("library-two");
    REQUIRE(folder.made);
    Editor first(folder, "agent --acp");
    FakeLink* const link = first.Start("one");
    first.Answer(*link, "s1", "ok");
    first.disk.Flush();
    AgentChatSession* const mine = first.library.Current();

    Editor second(folder, "agent --acp");
    AgentChatSession* const theirs = second.Titled("one");
    REQUIRE(theirs != nullptr);
    // 쓰고 있는 대화는 읽기만 한다.
    CHECK(!second.library.SetPinned(*theirs, true));
    CHECK(!second.library.Rename(*theirs, "stolen"));
    CHECK(!second.library.Delete(*theirs));
    second.library.Select(*theirs);
    CHECK(theirs->Access() == AgentChatAccess::OtherEditor);
    CHECK(theirs->Chat() != nullptr && theirs->Chat()->Entries().Size() == 2);
    CHECK(!second.Send("hello"));

    // 앞 에디터가 다른 대화를 이어 쓰고 닫은 뒤에 고정하면 새 기록 위에 적는다.
    Editor third(folder, "agent --acp");
    REQUIRE(first.library.Rename(*mine, "renamed"));
    FakeLink* const other = first.Start("two");
    first.Answer(*other, "s2", "ok");
    REQUIRE(first.library.Delete(*mine));
    first.disk.Flush();
    CHECK(third.Titled("one") != nullptr);
}

TEST(AgentChatLibrary_ChangesTheNewestRecord) {
    TestFolder folder("library-newest");
    REQUIRE(folder.made);
    {
        Editor made(folder, "agent --acp");
        made.Answer(*made.Start("one"), "s1", "ok");
    }

    Editor late(folder, "agent --acp");
    {
        Editor other(folder, "agent --acp");
        AgentChatSession* const chat = other.Titled("one");
        REQUIRE(chat != nullptr);
        REQUIRE(other.library.Rename(*chat, "renamed"));
    }

    // late의 목록은 옛 제목을 안다.
    AgentChatSession* const chat = late.Titled("one");
    REQUIRE(chat != nullptr);
    REQUIRE(late.library.SetPinned(*chat, true));
    CHECK(chat->Record().title.View() == "renamed");
    Editor again(folder, "agent --acp");
    REQUIRE(again.Titled("renamed") != nullptr);
    CHECK(again.Titled("renamed")->Record().pinned);
    CHECK(again.library.Chats()[0].Get() == again.Titled("renamed"));
}

TEST(AgentChatLibrary_KeepsUnsentMessages) {
    TestFolder folder("library-unsent");
    REQUIRE(folder.made);
    {
        Editor first(folder, "agent --acp");
        static_cast<void>(first.Start("one"));
        REQUIRE(first.Send("two"));
        REQUIRE(first.Send("three"));
        editor::AgentChatWaiting taken(first.allocator);
        AgentChat& chat = *first.library.Current()->Chat();
        REQUIRE(chat.TakeWaiting(chat.Waiting()[0].number, taken));
    }

    Editor second(folder, "agent --acp");
    AgentChatSession* const kept = second.Titled("one");
    REQUIRE(kept != nullptr);
    second.library.Select(*kept);
    REQUIRE(kept->Chat() != nullptr && kept->Chat()->Waiting().Size() == 1);
    CHECK(kept->Chat()->Waiting()[0].text.View() == "three");
    // 다시 켰다고 저절로 가지 않는다.
    second.library.Update();
    second.library.Update();
    CHECK(second.last->starts == 0 && !kept->Chat()->IsWorking());
    second.library.Continue(*kept);
    second.library.Update();
    CHECK(kept->Chat()->IsWorking() && kept->Chat()->Waiting().IsEmpty());
    second.disk.Flush();

    Editor third(folder, "agent --acp");
    AgentChatSession* const sent = third.Titled("one");
    REQUIRE(sent != nullptr);
    third.library.Select(*sent);
    REQUIRE(sent->Chat() != nullptr);
    CHECK(sent->Chat()->Waiting().IsEmpty());
}

TEST(AgentChatLibrary_TakesOverAClosedChat) {
    TestFolder folder("library-takeover");
    REQUIRE(folder.made);
    Editor second(folder, "agent --acp");
    AgentChatSession* theirs = nullptr;
    {
        Editor first(folder, "agent --acp");
        FakeLink* const link = first.Start("one");
        first.Answer(*link, "s1", "ok");
        first.disk.Flush();
        second.library.Load();
        theirs = second.Titled("one");
        REQUIRE(theirs != nullptr);
        second.library.Select(*theirs);
        CHECK(theirs->Access() == AgentChatAccess::OtherEditor);
        // 아직 쓰고 있으면 그대로다.
        CHECK(!second.library.TakeOver(*theirs));
        CHECK(theirs->Access() == AgentChatAccess::OtherEditor && theirs->Chat() != nullptr);
        REQUIRE(first.Send("two"));
    }

    // 닫은 뒤에는 그동안 더한 말까지 읽고 이어 말할 수 있다.
    REQUIRE(second.library.TakeOver(*theirs));
    CHECK(theirs->Access() == AgentChatAccess::Open);
    REQUIRE(theirs->Chat() != nullptr && theirs->Chat()->Turns().Size() == 2);
    CHECK(second.Send("three"));
}

// 에디터를 켜 둔 채 프로젝트를 바꾸면 목록을 새로 읽는다. 에이전트가 그대로여도 새 대화가 열려야
// 말할 수 있다.
TEST(AgentChatLibrary_OpensAChatAfterReloading) {
    TestFolder folder("library-reload");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    editor::AgentChatAgent agent(editor.allocator);
    REQUIRE(agent.name.TryAssign("Agent") && agent.command.TryAssign("agent --acp"));
    REQUIRE(editor.store.Open(folder.At("Assistant"), "C:/Other"));
    editor.library.Load();
    CHECK(editor.library.Current() == nullptr);
    editor.library.SetAgent(agent);
    REQUIRE(editor.library.Current() != nullptr);
    CHECK(editor.Send("one"));
}

TEST(AgentChatLibrary_TellsWhenToolsNeverConnect) {
    TestFolder folder("library-no-tools");
    REQUIRE(folder.made);
    const auto told = [](const AgentChat& chat) noexcept {
        usize count = 0;
        for (const editor::AgentChatEntry& entry : chat.Entries()) {
            count += entry.fault == AgentChatFault::NoEditor ? 1 : 0;
        }

        return count;
    };
    Editor editor(folder, "agent --acp");
    FakeLink* const link = editor.Start("one");
    const AgentChat& chat = *editor.library.Current()->Chat();
    editor.Say(*link, "{}", R"({"protocolVersion":1,"agentCapabilities":{}})");
    editor.Say(*link, "{}", R"({"sessionId":"s1"})");
    CHECK(told(chat) == 0);
    editor.Say(*link, "{}", R"({"stopReason":"end_turn"})");
    // 도구를 준비하기 전에 답을 마쳤을 수 있으므로 조금 기다린다.
    CHECK(told(chat) == 0 && !editor.library.NeedsUpdate());
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    CHECK(editor.library.NeedsUpdate());
    editor.library.Update();
    CHECK(told(chat) == 1);
    // 한 번만 알린다.
    REQUIRE(editor.Send("two"));
    editor.Say(*link, "{}", R"({"stopReason":"end_turn"})");
    REQUIRE(!chat.IsWorking());
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    editor.library.Update();
    CHECK(told(chat) == 1);

    FakeLink* const other = editor.Start("connected");
    editor.Answer(*other, "s2", "ok");
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    editor.library.Update();
    CHECK(told(*editor.library.Current()->Chat()) == 0);

    // 답을 마친 뒤 기다리는 사이에 이어지면 알리지 않는다.
    FakeLink* const late = editor.Start("late");
    editor.Say(*late, "{}", R"({"protocolVersion":1,"agentCapabilities":{}})");
    editor.Say(*late, "{}", R"({"sessionId":"s3"})");
    editor.Say(*late, "{}", R"({"stopReason":"end_turn"})");
    CHECK(editor.library.Connect(77, editor.token.View()));
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    editor.library.Update();
    CHECK(told(*editor.library.Current()->Chat()) == 0);
}

// 쓰던 글은 에이전트를 바꿔도 남는다. 말한 대화의 글은 그 대화의 것이다.
TEST(AgentChatLibrary_KeepsTheDraftWhenTheAgentChanges) {
    TestFolder folder("library-draft");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    editor.library.New();
    REQUIRE(editor.library.Current()->Chat()->Draft().text.TryAssign("half a thought"));
    editor::AgentChatAgent other(editor.allocator);
    REQUIRE(other.name.TryAssign("Other") && other.command.TryAssign("other --acp"));
    editor.library.SetAgent(other);
    AgentChatSession* const moved = editor.library.Current();
    CHECK(moved->Record().agent.View() == "Other");
    CHECK(moved->Chat()->Draft().text.View() == "half a thought");

    FakeLink* const link = editor.Start("said");
    CHECK(link != nullptr);
    AgentChatSession* const said = editor.library.Current();
    REQUIRE(said->Chat()->Draft().text.TryAssign("next"));
    REQUIRE(other.name.TryAssign("Third"));
    editor.library.SetAgent(other);
    CHECK(editor.library.Current() != said);
    CHECK(editor.library.Current()->Chat()->Draft().text.IsEmpty());
    CHECK(said->Chat()->Draft().text.View() == "next");
}

TEST(AgentChatLibrary_ReconnectsAndTellsTheState) {
    using editor::AgentChatEditorLink;
    TestFolder folder("library-reconnect");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    FakeLink* const link = editor.Start("one");
    editor.Say(*link, "{}", R"({"protocolVersion":1,"agentCapabilities":{}})");
    editor.Say(*link, "{}", R"({"sessionId":"s1"})");
    editor.Say(*link, "{}", R"({"stopReason":"end_turn"})");
    const AgentChatSession& chat = *editor.library.Current();
    // 사용자가 시키지 않았으면 기다리는 중이라고 하지 않는다.
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::None);

    const uint32 starts = link->starts;
    editor.library.Reconnect();
    CHECK(link->starts == starts + 1);
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::Connecting);
    const uint64 revision = editor.library.Revision();
    CHECK(editor.library.Connect(9, editor.token.View()));
    CHECK(editor.library.Revision() != revision);
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::Connected);

    // 이어졌다가 끊긴 것은 기다리는 중이 아니다.
    editor.library.Disconnect(9);
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::None);

    // 끝내 이어지지 않으면 다시 누를 수 있다.
    editor.library.Reconnect();
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::Connecting);
    FakeTime::Now() += AgentChatLibrary::ReconnectWaitMilliseconds;
    CHECK(editor.library.EditorLink(chat) == AgentChatEditorLink::None);
}

// 오래 쉬던 대화를 다시 이어도 이어지기를 처음부터 기다린다.
TEST(AgentChatLibrary_WaitsAgainAfterReconnecting) {
    TestFolder folder("library-wait-again");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    FakeLink* const link = editor.Start("one");
    editor.Say(*link, "{}", R"({"protocolVersion":1,"agentCapabilities":{}})");
    editor.Say(*link, "{}", R"({"sessionId":"s1"})");
    editor.Say(*link, "{}", R"({"stopReason":"end_turn"})");
    AgentChat& chat = *editor.library.Current()->Chat();
    const auto told = [&chat]() noexcept {
        usize count = 0;
        for (const editor::AgentChatEntry& entry : chat.Entries()) {
            count += entry.kind == editor::AgentChatEntryKind::Notice ? 1 : 0;
        }

        return count;
    };
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    editor.library.Update();
    REQUIRE(told() == 1);

    FakeTime::Now() += 60000;
    editor.library.Reconnect();
    editor.library.Update();
    CHECK(told() == 1);
    FakeTime::Now() += AgentChatLibrary::ConnectWaitMilliseconds;
    editor.library.Update();
    CHECK(told() == 2);
}

TEST(AgentChatLibrary_LimitsWorkingChats) {
    TestFolder folder("library-limits");
    REQUIRE(folder.made);
    FakeTime::Now() = 1000;
    Editor editor(folder, "agent --acp");
    FakeLink* links[AgentChatLibrary::MaxWorking] = {};
    constexpr StringView Names[] = {"a", "b", "c"};
    for (usize index = 0; index < AgentChatLibrary::MaxWorking; ++index) {
        links[index] = editor.Start(Names[index]);
    }

    CHECK(editor.library.WorkingCount() == AgentChatLibrary::MaxWorking);
    FakeLink* const waiting = editor.Start("d");
    CHECK(waiting->starts == 0);
    editor.library.Update();
    CHECK(waiting->starts == 0);
    // 하나가 끝나면 간다. 보지 않던 답은 남는다.
    editor.Answer(*links[0], "s1", "ok");
    CHECK(waiting->starts == 1 || editor.library.NeedsUpdate());
    editor.library.Update();
    CHECK(waiting->starts == 1);
    REQUIRE(editor.Titled("a") != nullptr);
    CHECK(editor.Titled("a")->Chat()->IsUnseen());

    // 오래 쉰 프로그램은 끝낸다. 보고 있는 것과 일하는 것은 아니다.
    CHECK(links[0]->running);
    FakeTime::Now() += AgentChatLibrary::IdleProgramMilliseconds;
    editor.library.Update();
    CHECK(!links[0]->running && links[1]->running);
    editor.library.EndAll();
    CHECK(!links[1]->running && editor.library.WorkingCount() == 0);
}

// 사용자의 답을 기다리는 대화는 자리를 쓰지 않는다. 물음 셋이 새 대화를 막으면 안 된다.
TEST(AgentChatLibrary_AskingChatsLeaveRoom) {
    TestFolder folder("library-asking");
    REQUIRE(folder.made);
    FakeTime::Now() = 1000;
    Editor editor(folder, "agent --acp");
    constexpr StringView Names[] = {"a", "b", "c"};
    FakeLink* asking = nullptr;
    for (const StringView name : Names) {
        asking = editor.Start(name);
    }

    static_cast<void>(editor.library.Connect(1, editor.token.View()));
    editor.Say(*asking, "{}", R"({"protocolVersion":1,"agentCapabilities":{}})");
    editor.Say(*asking, "{}", R"({"sessionId":"s"})");
    FakeLink* const next = editor.Start("d");
    CHECK(next->starts == 0 && editor.library.BusyCount() == AgentChatLibrary::MaxWorking);
    // 보내지 못한 말이 있는 대화는 빈 대화가 아니다. 새 대화는 따로 열린다.
    AgentChatSession* const held = editor.library.Current();
    editor.library.New();
    CHECK(editor.library.Current() != held);
    AgentChatSession* const blank = editor.library.Current();
    editor.library.New();
    CHECK(editor.library.Current() == blank);

    REQUIRE(asking->Say(
        R"({"jsonrpc":"2.0","id":7,"method":"session/request_permission","params":{"sessionId":"s","toolCall":{"toolCallId":"u","title":"u"},"options":[{"optionId":"z","name":"Ok","kind":"allow_once"}]}})"));
    editor.library.Update();
    editor.library.Update();
    CHECK(next->starts == 1);
    CHECK(editor.library.WorkingCount() == AgentChatLibrary::MaxWorking + 1);
    CHECK(editor.library.BusyCount() == AgentChatLibrary::MaxWorking);
    editor.library.EndAll();
}

// 에디터를 닫기 전이다. 멈춘 대화의 자리가 나도 기다리던 말은 가지 않는다.
TEST(AgentChatLibrary_StopsEveryChat) {
    TestFolder folder("library-stop");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    constexpr StringView Names[] = {"a", "b", "c"};
    for (const StringView name : Names) {
        static_cast<void>(editor.Start(name));
    }

    FakeLink* const waiting = editor.Start("d");
    editor.library.StopAll();
    editor.library.Update();
    editor.library.Update();
    CHECK(editor.library.WorkingCount() == 0 && !editor.library.NeedsUpdate());
    CHECK(waiting->starts == 0);
    REQUIRE(editor.library.Current() != nullptr);
    CHECK(editor.library.Current()->Chat()->Waiting().Size() == 1);
    // 사용자가 다시 보내면 간다.
    editor.library.Continue(*editor.library.Current());
    editor.library.Update();
    CHECK(waiting->starts == 1);
}

TEST(AgentChatLibrary_WaitsAfterFailure) {
    TestFolder folder("library-waits");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    FakeLink* const link = editor.Start("one");
    REQUIRE(editor.Send("two"));
    AgentChat& chat = *editor.library.Current()->Chat();
    REQUIRE(link->End("crashed"));
    editor.library.Update();
    editor.library.Update();
    // 실패한 뒤에는 사용자가 다시 보낼 때까지 기다린다.
    CHECK(chat.Waiting().Size() == 1 && !chat.IsWorking());
    editor.library.Continue(*editor.library.Current());
    editor.library.Update();
    CHECK(chat.Waiting().IsEmpty() && chat.IsWorking());
}

TEST(AgentChatLibrary_AsksAboutLevelEditsPerChat) {
    using editor::AgentChatGate;
    using editor::AgentChatLevelEdits;
    TestFolder folder("library-level-edits");
    REQUIRE(folder.made);
    {
        Editor editor(folder, "agent --acp");
        AsksPerChat(editor);
    }

    // 다시 켜도 그 대화는 묻는다.
    Editor again(folder, "agent --acp");
    AgentChatSession* const kept = again.Titled("careful");
    REQUIRE(kept != nullptr);
    again.library.Select(*kept);
    REQUIRE(kept->Chat() != nullptr);
    CHECK(kept->Chat()->Gate() == AgentChatGate::Ask);
    CHECK(kept->Chat()->Option(AgentChatLevelEdits::Option)->current.View() ==
          AgentChatLevelEdits::Ask);
}

TEST(AgentChatLibrary_ConnectsToolsByToken) {
    TestFolder folder("library-tools");
    REQUIRE(folder.made);
    Editor editor(folder, "agent --acp");
    static_cast<void>(editor.Start("one"));
    String first(editor.allocator);
    REQUIRE(first.TryAssign(editor.token.View()));
    AgentChat* const chat = editor.library.Current()->Chat();
    CHECK(first.ByteCount() == 32);
    CHECK(!editor.library.Connect(4, "guess") && !editor.library.Connect(4, {}));
    CHECK(editor.library.Connect(5, first.View()));
    CHECK(!editor.library.Connect(6, first.View()));
    CHECK(editor.library.ChatOf(5) == chat && editor.library.ChatOf(6) == nullptr);
    CHECK(editor.library.ChatOf(0) == nullptr);
    editor.library.Disconnect(5);
    CHECK(editor.library.ChatOf(5) == nullptr);
    // 다시 띄운 프로그램의 토큰은 다르다.
    chat->EndNow();
    REQUIRE(editor.Send("again"));
    CHECK(editor.token.View() != first.View());
    CHECK(!editor.library.Connect(7, first.View()));
}

TEST(AgentChatLibrary_ReadsChatsOfOtherAgents) {
    TestFolder folder("library-agents");
    REQUIRE(folder.made);
    {
        Editor editor(folder, "agent --acp");
        editor.Answer(*editor.Start("one"), "s1", "ok");
    }

    // 명령이 바뀐 에이전트에는 저절로 이어 말하지 않는다.
    Editor editor(folder, "other --acp");
    AgentChatSession* const chat = editor.Titled("one");
    REQUIRE(chat != nullptr);
    editor.library.Select(*chat);
    CHECK(chat->Access() == AgentChatAccess::OtherAgent && !editor.Send("more"));
    editor.library.Adopt(*chat);
    CHECK(chat->Access() == AgentChatAccess::Open && chat->Record().session.IsEmpty());
    CHECK(editor.Send("more"));
}

} // namespace agent_chat_library_tests_file
