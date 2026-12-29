#include "NetServerCommands.h"

#include "NetGameLog.h"
#include "NetHostShared.h"
#include "NetServerHost.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetSession/NetAuthProvider.h>
#include <World/World.h>

namespace rocks::net {
namespace {

constexpr StringView CutNote = "\n(the reply was too long and is cut here)";
// 큰 인자로 보내지 않아도 되는 크기다. net.rpc.max_large_bytes가 0이어도 이만큼은 간다.
constexpr usize SmallReplyBytes = 900;
// 인자의 길이가 차지하는 자리다.
constexpr usize LengthBytes = 8;
// 확정되지 않은 신뢰 RPC가 상한의 이 몫을 넘으면 답을 쥔다.
constexpr usize ReplyShare = 4;

// 줄의 첫 낱말이다. 콘솔이 이름을 가르는 것과 같다.
StringView NameOf(StringView line) noexcept {
    const StringView trimmed = line.TrimAscii();
    usize end = 0;
    while (end < trimmed.ByteCount() && trimmed.Data()[end] != ' ' && trimmed.Data()[end] != '\t') {
        ++end;
    }

    return trimmed.SliceBytes(0, end);
}

// 서버를 바꾸지 않고 보기만 하는 명령이다. 파일을 쓰거나 통신을 흔드는 것은 넣지 않는다.
bool OnlyShows(StringView name) noexcept {
    constexpr StringView Names[] = {
        "net.status",  "net.conns", "net.conn", "net.stats",  "net.schema", "net.object",
        "net.schemas", "net.top",   "net.rpcs", "net.levels", "net.assets", "net.player",
        "obj.list",    "obj.get",   "net.why",  "net.scope",  "net.grid",   "net.filters",
    };
    for (const StringView known : Names) {
        if (known == name) {
            return true;
        }
    }

    return false;
}

bool MayRunLines(const NetSessionPlayer& player) noexcept {
    return (player.AuthFlags() & (NetAuthAdmin | NetAuthDeveloper)) != 0;
}

} // namespace

class NetServerCommands::Sink final : public config::ConsoleSink {
public:
    Sink(SharedPtr<Reply> reply, ObjectHandle caller, usize maxBytes) noexcept
        : reply_(Move(reply)), caller_(caller), maxBytes_(maxBytes) {
    }

    ~Sink() override {
        reply_->finished = true;
    }

    // 넘치거나 담을 메모리가 없으면 자른다. 명령은 그대로 돈다.
    Result<void> Write(StringView text) noexcept override {
        if (text.IsValidUtf8()) {
            Keep(text);
            return Result<void>::Success();
        }

        // 값에 든 틀린 byte 하나가 답 전체를 버리게 두지 않는다. 답은 바른 UTF-8이어야 간다.
        for (const char letter : text) {
            const char shown[] = {static_cast<uint8>(letter) < 0x80 ? letter : '?'};
            Keep(StringView(shown, 1));
        }

        return Result<void>::Success();
    }

    ObjectHandle Caller() const noexcept override {
        return caller_;
    }

private:
    void Keep(StringView text) noexcept {
        Reply& reply = *reply_;
        if (reply.cut) {
            return;
        }

        const StringView kept = text.LeftBytesAtCodePoint(maxBytes_ - reply.text.ByteCount());
        reply.cut = !reply.text.TryAppend(kept) || kept.ByteCount() != text.ByteCount();
    }

    SharedPtr<Reply> reply_;
    ObjectHandle caller_;
    usize maxBytes_;
};

NetServerCommands::~NetServerCommands() {
    Detach();
}

void NetServerCommands::Attach(World& world) noexcept {
    Detach();
    world_ = &world;
    if (auto* gameplay = world.GetSubsystem<GameplayWorldSubsystem>()) {
        gameplay->SetServerCommandHandler(this);
    }
}

void NetServerCommands::Detach() noexcept {
    if (world_ == nullptr) {
        return;
    }

    if (world_->State() != WorldState::Destroyed) {
        if (auto* gameplay = world_->GetSubsystem<GameplayWorldSubsystem>()) {
            gameplay->SetServerCommandHandler(nullptr);
        }
    }

    world_ = nullptr;
    lines_.Clear();
    ReportRefused(true);
}

StringView NetServerCommands::Refusal(const NetSessionPlayer& player,
                                      StringView line) const noexcept {
    const StringView name = NameOf(line);
    if (name.IsEmpty() || !IsNetSessionText(line, PlayerController::MaxServerCommandBytes)) {
        return "the line is empty, too long or has control characters";
    }

    if (!MayRunLines(player)) {
        return "this account may not run console lines on the server";
    }

    if (shared_.settings == nullptr || shared_.settings->UsesReleaseRules()) {
        return "this server has no console";
    }

    if ((player.AuthFlags() & NetAuthAdmin) == 0 && !OnlyShows(name)) {
        if (!shared_.settings->HasCheatFlag(name)) {
            return "a developer may only run cheats and commands that show the state of the server";
        }

        // 콘솔은 치트가 꺼져 있어도 치트 변수를 읽고 되돌리게 둔다. 되돌리면 운영하는 서버의 값이
        // 바뀐다.
        if (!shared_.settings->CheatsAllowed({})) {
            return "cheats are off on this server";
        }
    }

    return CountLines(player.Id()) >= MaxLines ? "too many lines are waiting for their reply"
                                               : StringView();
}

usize NetServerCommands::CountLines(uint32 connection) const noexcept {
    usize count = 0;
    for (const Line& line : lines_) {
        count += line.connection == connection ? 1 : 0;
    }

    return count;
}

void NetServerCommands::OnServerCommand(ObjectHandle controller, StringView line) noexcept {
    const NetSessionPlayer* player = host_.PlayerOf(controller);
    if (player == nullptr) {
        // 서버의 게임 코드가 부른 것이거나 이미 나가는 사람이다.
        Log::Info(LogNetAudit, "A console line of a player without a connection was dropped");
        return;
    }

    // 형태가 틀린 줄의 내용은 적지 않는다. 줄바꿈이 가짜 기록을 만들 수 있다.
    const bool readable = IsNetSessionText(line, PlayerController::MaxServerCommandBytes);
    const StringView shown = readable ? line : StringView("(not shown)");
    StringView refusal = Refusal(*player, line);
    StringView outcome;
    if (refusal.IsEmpty()) {
        if (auto ran = TryRun(*player, controller, line, outcome); !ran) {
            refusal = StringView(ErrorCodeName(ran.Error()));
        }
    }

    if (refusal.IsEmpty()) {
        Log::Info(LogNetAudit, "Player {Player} ({Account}) ran a console line, {Outcome}: {Line}",
                  player->Id(), player->Account(), outcome, shown);
        return;
    }

    if (MayRunLines(*player) || ShouldLogRefused(player->Id())) {
        Log::Info(LogNetAudit,
                  "Player {Player} ({Account}) was refused a console line, {Why}: {Line}",
                  player->Id(), player->Account(), refusal, shown);
    }

    Refuse(player->Id(), refusal);
}

bool NetServerCommands::ShouldLogRefused(uint32 connection) noexcept {
    ReportRefused(false);
    for (Refused& known : refused_) {
        if (known.connection == connection) {
            ++known.quiet;
            return false;
        }
    }

    // 메모리가 없으면 다음 것도 적는다.
    (void)refused_.TryPushBack(Refused{.connection = connection, .loggedNs = host_.NowNs()});
    return true;
}

void NetServerCommands::ReportRefused(bool all) noexcept {
    const uint64 now = refused_.IsEmpty() ? 0 : host_.NowNs();
    for (usize index = 0; index < refused_.Size();) {
        Refused& entry = refused_[index];
        if (!all && now - entry.loggedNs < RefusalReportNs &&
            !host_.ControllerOf(entry.connection).IsNull()) {
            ++index;
            continue;
        }

        if (entry.quiet != 0) {
            Log::Info(LogNetAudit,
                      "Player {Player} was refused {Count} more console lines, this account may "
                      "not run them",
                      entry.connection, entry.quiet);
        }

        // 다음 것은 다시 적는다.
        (void)refused_.TryRemoveAtSwap(index);
    }
}

Result<void> NetServerCommands::TryRun(const NetSessionPlayer& player, ObjectHandle controller,
                                       StringView line, StringView& outcome) noexcept {
    const usize large = shared_.Replication().rpc.LargeLimit();
    usize most = PlayerController::MaxServerReplyBytes;
    if (large < most + LengthBytes) {
        most = large > SmallReplyBytes + LengthBytes ? large - LengthBytes : SmallReplyBytes;
    }

    auto reply = SharedPtr<Reply>::TryMake(NetAllocator());
    if (!reply) {
        return Result<void>::Failure(reply.Error());
    }

    if (auto added = lines_.TryPushBack(Line{.connection = player.Id(), .reply = reply.Value()});
        !added) {
        return added;
    }

    auto sink = SharedPtr<Sink>::TryMake(NetAllocator(), Move(reply.Value()), controller,
                                         most - CutNote.ByteCount());
    if (!sink) {
        (void)lines_.TryPopBack();
        return Result<void>::Failure(sink.Error());
    }

    auto executed = shared_.settings->ExecuteConsoleLine(line, Move(sink.Value()));
    if (!executed) {
        // sink는 이미 놓였다. 까닭은 부른 쪽이 답한다.
        (void)lines_.TryPopBack();
        return Result<void>::Failure(executed.Error());
    }

    switch (executed.Value()) {
    case config::ConsoleLineResult::Rejected:
        outcome = "which the console rejected";
        break;
    case config::ConsoleLineResult::Unknown:
        outcome = "which the console does not know";
        break;
    default:
        outcome = "which the console accepted";
        break;
    }

    return Result<void>::Success();
}

void NetServerCommands::Refuse(uint32 connection, StringView why) noexcept {
    if (CountLines(connection) >= MaxReplies) {
        return;
    }

    // 본문 안이라 여기서 PlayerController를 부르지 않는다. 앞 줄의 답 뒤에 선다.
    auto reply = SharedPtr<Reply>::TryMake(NetAllocator());
    StringBuilder<> text(NetAllocator());
    text.AppendFormat("refused: {}", why);
    if (reply && text.Status() && reply.Value()->text.TryAssign(text.View())) {
        reply.Value()->finished = true;
        (void)lines_.TryPushBack(Line{.connection = connection, .reply = Move(reply.Value())});
    }
}

bool NetServerCommands::IsFirst(usize index) const noexcept {
    for (usize before = 0; before < index; ++before) {
        if (lines_[before].connection == lines_[index].connection) {
            return false;
        }
    }

    return true;
}

bool NetServerCommands::TryAnswer(const Line& line) noexcept {
    const ObjectHandle controller = host_.ControllerOf(line.connection);
    NetWorldReplication* replication = host_.Replication();
    if (controller.IsNull() || replication == nullptr) {
        return true; // 나갔거나 받을 객체가 없다
    }

    if (!line.reply->finished) {
        return false;
    }

    // 느린 회선에 답이 쌓여 물은 사람이 끊기지 않게 한다.
    const usize limit = shared_.Replication().rpc.maxPendingBytes / ReplyShare;
    if (replication->Replication().Rpcs().PendingBytes(host_.ReplicationLinkOf(line.connection)) >
        limit) {
        return false;
    }

    Reply& reply = *line.reply;
    if (reply.cut) {
        (void)reply.text.TryAppend(CutNote);
    }

    const StringView text = reply.text.IsEmpty() ? StringView("done") : reply.text.View();
    (void)world_->With<PlayerController>(
        controller, [text](PlayerController& value) noexcept { value.SendServerReply(text); });
    return true;
}

void NetServerCommands::SendReplies() noexcept {
    ReportRefused(false);
    for (usize index = 0; index < lines_.Size();) {
        // 답은 친 차례대로 간다.
        if (IsFirst(index) && TryAnswer(lines_[index])) {
            (void)lines_.TryRemoveAt(index);
        } else {
            ++index;
        }
    }
}

} // namespace rocks::net
