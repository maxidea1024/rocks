#include "NetGameCommands.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetHost.h>

namespace rocks::net::net_game_detail {
namespace {

// 대상이 없으면 안내를 쓰고 null이다.
NetHost* HostOf(cvar::CommandContext& context) noexcept {
    NetHost* host = context.Target<NetHost>();
    if (host == nullptr) {
        (void)context.Write("no game is running\n");
    }

    return host;
}

Result<void> RunOpen(cvar::CommandContext& context, StringView address) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    if (address.IsEmpty()) {
        return context.Write("usage: net.open <address>[:port]\n");
    }

    NetConnectDesc desc;
    desc.host = address;
    desc.playerName = NetPlayerNameSetting();
    auto started = host->TryConnect(desc);
    if (started) {
        return context.Write("connecting; net.status shows the progress\n");
    }

    if (started.Error() == ErrorCode::Busy) {
        return context.Write("already connected; use net.disconnect first\n");
    }

    StringBuilder<> text(context.GetAllocator());
    auto written = text.TryAppendFormat("cannot connect: {}\n", ErrorCodeName(started.Error()));
    return written ? context.Write(text.View()) : Result<void>::Failure(written.Error());
}

Result<void> RunDisconnect(cvar::CommandContext& context) noexcept {
    if (NetHost* host = HostOf(context)) {
        host->Disconnect();
    }

    return Result<void>::Success();
}

Result<void> RunStatus(cvar::CommandContext& context) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    auto described = host->DescribeStatus(text);
    return described ? context.Write(text.View()) : Result<void>::Failure(described.Error());
}

// "<타입>": 도구 이름이다.
Result<void> RunSchema(cvar::CommandContext& context, StringView typeName) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    if (typeName.IsEmpty()) {
        return context.Write("usage: net.schema <class>\n");
    }

    StringBuilder<> text(context.GetAllocator());
    auto described = host->DescribeSchema(typeName, text);
    return described ? context.Write(text.View()) : Result<void>::Failure(described.Error());
}

// "<연결> [문구]"
Result<void> RunKick(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    const usize space = arguments.Find(" ", StringComparison::CaseSensitive);
    const StringView number = space == IndexNone ? arguments : arguments.SliceBytes(0, space);
    const StringView reason =
        space == IndexNone ? StringView()
                           : arguments.SliceBytes(space + 1, arguments.ByteCount() - space - 1);
    auto id = TryParseUInt64(number);
    if (!id || id.Value() > NumericLimits<uint32>::Max()) {
        return context.Write("usage: net.kick <connection> [reason]\n");
    }

    if (!host->TryKick(static_cast<uint32>(id.Value()), reason)) {
        return context.Write("no such player\n");
    }

    return Result<void>::Success();
}

// 콘솔에 쓰거나 실패를 돌려준다.
Result<void> Finish(cvar::CommandContext& context, Result<void> described,
                    const StringBuilderBase& text) noexcept {
    if (!described) {
        return described;
    }

    return context.Write(text.View());
}

// 끝의 수를 떼어 낸다. 없으면 number는 그대로다.
StringView SplitLastNumber(StringView arguments, uint32& number) noexcept {
    usize start = arguments.ByteCount();
    while (start != 0 && arguments.Data()[start - 1] != ' ') {
        --start;
    }

    const auto parsed = TryParseUInt64(arguments.SliceBytes(start, arguments.ByteCount() - start));
    if (start == 0 || !parsed || parsed.Value() > NumericLimits<uint32>::Max()) {
        return arguments;
    }

    number = static_cast<uint32>(parsed.Value());
    return arguments.SliceBytes(0, start).TrimAscii();
}

// "<번호 | 이름 | "따옴표 이름"> [연결]"에서 객체를 준다. 없으면 비어 있다. 따옴표는 그대로 둔다.
// 묶은 수를 이름으로 보는 것은 NetHost다. 0번 연결은 없으므로 비어 있다. 모든 연결로 읽으면 잘못
// 적은 것을 모른다.
StringView SplitTarget(StringView arguments, uint32& connection) noexcept {
    StringView target = arguments.TrimAscii();
    if (!target.EndsWith("\"")) {
        const usize whole = target.ByteCount();
        target = SplitLastNumber(target, connection);
        if (target.ByteCount() != whole && connection == 0) {
            return {};
        }
    }

    return target == "\"\"" ? StringView() : target;
}

Result<void> RunObject(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    uint32 connection = 0;
    const StringView target = SplitTarget(arguments, connection);
    if (target.IsEmpty()) {
        return context.Write("usage: net.object <number | name | \"name with a number 3\"> "
                             "[connection]\n");
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeObject(target, connection, text), text);
}

Result<void> RunWhy(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    uint32 connection = 0;
    const StringView target = SplitTarget(arguments, connection);
    if (target.IsEmpty()) {
        return context.Write("usage: net.why <number | name | \"name with a number 3\"> "
                             "[connection]\n");
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeWhy(target, connection, text), text);
}

// "<연결>"
Result<void> RunScope(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    const auto parsed = TryParseUInt64(arguments.TrimAscii());
    if (!parsed || parsed.Value() == 0 || parsed.Value() > NumericLimits<uint32>::Max()) {
        return context.Write("usage: net.scope <connection>; net.conns lists the connections\n");
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeScope(static_cast<uint32>(parsed.Value()), text), text);
}

Result<void> RunGrid(cvar::CommandContext& context) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeGrid(text), text);
}

Result<void> RunFilters(cvar::CommandContext& context) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeFilters(text), text);
}

Result<void> RunSchemas(cvar::CommandContext& context) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeSchemas(text), text);
}

// "[schemas | objects | fields] [연결]"
Result<void> RunTop(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    uint32 connection = 0;
    StringView view = arguments.TrimAscii();
    const auto only = TryParseUInt64(view);
    if (view.IsEmpty()) {
        view = "schemas";
    } else if (only && only.Value() <= NumericLimits<uint32>::Max()) {
        view = "schemas"; // 연결만 주었다
        connection = static_cast<uint32>(only.Value());
    } else {
        view = SplitLastNumber(view, connection);
    }

    StringBuilder<> text(context.GetAllocator());
    auto described = host->DescribeTraffic(view, connection, text);
    if (!described && described.Error() == ErrorCode::InvalidArgument) {
        return context.Write("usage: net.top [schemas | objects | fields] [connection]\n");
    }

    return Finish(context, Move(described), text);
}

// "[이름]": "Door::Open"의 앞부분이나 전체다.
Result<void> RunRpcs(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeRpcs(arguments.TrimAscii(), text), text);
}

// "[연결]"
Result<void> RunDumpState(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    const StringView given = arguments.TrimAscii();
    const auto parsed = TryParseUInt64(given);
    if (!given.IsEmpty() && (!parsed || parsed.Value() > NumericLimits<uint32>::Max())) {
        return context.Write("usage: net.dump_state [connection]\n");
    }

    StringBuilder<> text(context.GetAllocator());
    const uint32 connection = given.IsEmpty() ? 0 : static_cast<uint32>(parsed.Value());
    return Finish(context, host->DumpState(connection, text), text);
}

// "[레벨의 이름 | key | 연결]"
Result<void> RunLevels(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringView target = arguments.TrimAscii();
    uint32 connection = 0;
    if (const auto parsed = TryParseUInt64(target);
        parsed && parsed.Value() <= NumericLimits<uint32>::Max()) {
        connection = static_cast<uint32>(parsed.Value());
        target = StringView();
    } else if (target.ByteCount() >= 2 && target.StartsWith("\"") && target.EndsWith("\"")) {
        target = target.SliceBytes(1, target.ByteCount() - 2); // 수로 보이는 이름이다
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeLevels(target, connection, text), text);
}

Result<void> RunAssets(cvar::CommandContext& context, StringView) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->DescribeAssets(text), text);
}

// "[연결]"
Result<void> RunPlayer(cvar::CommandContext& context, StringView arguments) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    const StringView given = arguments.TrimAscii();
    const auto parsed = TryParseUInt64(given);
    if (!given.IsEmpty() && (!parsed || parsed.Value() > NumericLimits<uint32>::Max())) {
        return context.Write("usage: net.player [connection]\n");
    }

    StringBuilder<> text(context.GetAllocator());
    const uint32 connection = given.IsEmpty() ? 0 : static_cast<uint32>(parsed.Value());
    return Finish(context, host->DescribePlayers(connection, text), text);
}

Result<void> RunServerExec(cvar::CommandContext& context, StringView line) noexcept {
    NetHost* host = HostOf(context);
    if (host == nullptr) {
        return Result<void>::Success();
    }

    if (line.IsEmpty()) {
        return context.Write("usage: net.server.exec <console line>\n");
    }

    StringBuilder<> text(context.GetAllocator());
    return Finish(context, host->SendServerLine(line, text), text);
}

constinit cvar::ConsoleCommand OpenCommand =
    cvar::Command<&RunOpen>("net.open").Help("Join a server: net.open 127.0.0.1:7777");
constinit cvar::ConsoleCommand DisconnectCommand =
    cvar::Command<&RunDisconnect>("net.disconnect").Help("Leave the server");
constinit cvar::ConsoleCommand StatusCommand =
    cvar::Command<&RunStatus>("net.status").Help("Print the network state of this game");
constinit cvar::ConsoleCommand KickCommand =
    cvar::Command<&RunKick>("net.kick")
        .Help("Remove a player from the server: net.kick 3 Too many team kills");
constinit cvar::ConsoleCommand SchemaCommand =
    cvar::Command<&RunSchema>("net.schema")
        .Help("Print how a class is replicated, or why it cannot be: net.schema Pawn");
constinit cvar::ConsoleCommand ObjectCommand =
    cvar::Command<&RunObject>("net.object")
        .Help("Print the replicated state of an object and who has it, or why an actor is not "
              "replicated: net.object 12, net.object Main Door, net.object 12 3 for connection 3");
constinit cvar::ConsoleCommand WhyCommand = cvar::Command<&RunWhy>("net.why").Help(
    "Explain why each connection receives an actor or not. With a connection, print "
    "everything that keeps the actor away, its distance and how far sending it is: "
    "net.why Main Door, net.why 12 3 for connection 3");
constinit cvar::ConsoleCommand ScopeCommand =
    cvar::Command<&RunScope>("net.scope")
        .Help("Count what a connection receives and why, what is kept away from it and why, what "
              "waits longest to be sent and what came in or left last: net.scope 3");
constinit cvar::ConsoleCommand GridCommand =
    cvar::Command<&RunGrid>("net.grid")
        .Help("Print how the actors that replicate by distance are spread over the grid, the "
              "fullest cells and the classes with the largest cull distance");
constinit cvar::ConsoleCommand FiltersCommand =
    cvar::Command<&RunFilters>("net.filters")
        .Help("List the filters of the game with the actors that use them, how often they were "
              "asked and how long an answer takes");
constinit cvar::ConsoleCommand SchemasCommand =
    cvar::Command<&RunSchemas>("net.schemas")
        .Help("List the classes this world can replicate. A server and its clients print the "
              "same hashes");
constinit cvar::ConsoleCommand TopCommand = cvar::Command<&RunTop>("net.top").Help(
    "Print what the server sent most in the last second: net.top schemas, or objects "
    "and fields while net.stats.fields is on");
constinit cvar::ConsoleCommand RpcsCommand =
    cvar::Command<&RunRpcs>("net.rpcs")
        .Help("Count what happened to each RPC of this world and why some were dropped. With a "
              "name, also list the objects where it is waiting and for what: net.rpcs Door::Open");
constinit cvar::ConsoleCommand DumpStateCommand =
    cvar::Command<&RunDumpState>("net.dump_state")
        .Help("Write the whole replicated state to Saved/NetStates to compare a server with a "
              "client. A server needs the connection: net.dump_state 3");

constinit cvar::ConsoleCommand LevelsCommand =
    cvar::Command<&RunLevels>("net.levels")
        .Help("List the levels with replicated actors and which connections have them open: "
              "net.levels, net.levels 3 for connection 3, net.levels Cell_1 for its actors");
constinit cvar::ConsoleCommand AssetsCommand =
    cvar::Command<&RunAssets>("net.assets")
        .Help("List the prefabs the server spawned from that this client is still loading or "
              "cannot use");
constinit cvar::ConsoleCommand PlayerCommand =
    cvar::Command<&RunPlayer>("net.player")
        .Help("Print the controller, player state and pawn of each player and how far this side "
              "has linked them: net.player, net.player 3 for connection 3");
constinit cvar::ConsoleCommand ServerExecCommand =
    cvar::Command<&RunServerExec>("net.server.exec")
        .Help("Run a console line on the server this game is connected to. The account needs the "
              "right to do so: net.server.exec net.status");

} // namespace

Result<void> RegisterCommands(config::ConfigContext& context) noexcept {
    return context.Register(OpenCommand, DisconnectCommand, StatusCommand, KickCommand,
                            SchemaCommand, ObjectCommand, WhyCommand, ScopeCommand, GridCommand,
                            FiltersCommand, SchemasCommand, TopCommand, RpcsCommand,
                            DumpStateCommand, LevelsCommand, AssetsCommand, PlayerCommand,
                            ServerExecCommand);
}

Span<const cvar::ConsoleCommand* const> Commands() noexcept {
    static const cvar::ConsoleCommand* const List[] = {
        &OpenCommand,    &DisconnectCommand, &StatusCommand,    &KickCommand,      &SchemaCommand,
        &ObjectCommand,  &WhyCommand,        &ScopeCommand,     &GridCommand,      &FiltersCommand,
        &SchemasCommand, &TopCommand,        &RpcsCommand,      &DumpStateCommand, &LevelsCommand,
        &AssetsCommand,  &PlayerCommand,     &ServerExecCommand};
    return Span<const cvar::ConsoleCommand* const>(List);
}

} // namespace rocks::net::net_game_detail
