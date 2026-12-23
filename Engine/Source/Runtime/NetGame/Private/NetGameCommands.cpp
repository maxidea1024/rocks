#include "NetGameCommands.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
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

} // namespace

Result<void> RegisterCommands(config::ConfigContext& context) noexcept {
    return context.Register(OpenCommand, DisconnectCommand, StatusCommand, KickCommand,
                            SchemaCommand);
}

Span<const cvar::ConsoleCommand* const> Commands() noexcept {
    static const cvar::ConsoleCommand* const List[] = {
        &OpenCommand, &DisconnectCommand, &StatusCommand, &KickCommand, &SchemaCommand};
    return Span<const cvar::ConsoleCommand* const>(List);
}

} // namespace rocks::net::net_game_detail
