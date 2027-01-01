#include <NetGame/NetHost.h>

#include "NetClientHost.h"
#include "NetHostShared.h"
#include "NetObjectLookup.h"
#include "NetPlayerText.h"
#include "NetRosterText.h"
#include "NetServerHost.h"
#include "NetServerViews.h"
#include "NetWorldReceiver.h"

#include <Base/Compiler.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Meta/TypeSchema.h>
#include <NetReplication/NetClientRpcs.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetServerRpcs.h>
#include <NetReplication/NetTypeNames.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 복제를 들여다보는 콘솔 명령의 본문이다(Docs/Design/GameNetworking 6.42–6.44절): net.object,
// net.schemas, net.top, net.dump_state, net.levels(6.57절), net.assets(6.59절), net.player(6.65절),
// net.rpcs(8.19절), net.why, net.scope, net.grid, net.filters(7.31절).
// 읽기만 하고 게임 코드를 부르지 않는다.
namespace rocks::net {
namespace {

constexpr StringView NoWorldText = "no replicated world is open\n";
constexpr StringView OnlyServerText = "only the server decides who receives an actor; a developer "
                                      "can run this there with net.server.exec\n";

// ASCII 대소문자를 가리지 않는다.
bool IsSameName(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() && left.StartsWith(right);
}
} // namespace

Result<void> NetHost::DescribeObject(StringView target, uint32 connectionId,
                                     StringBuilderBase& out) noexcept {
    const NetObjectSide side{.server = server_ ? server_->Replication() : nullptr,
                             .client = receiver_.Get()};
    if (world_ == nullptr || (side.server == nullptr && side.client == nullptr)) {
        return out.TryAppend(NoWorldText);
    }

    NetObjectTextOptions options;
    Array<uint32> shown(NetAllocator());
    if (side.server != nullptr) {
        options.connection = server_->ReplicationLinkOf(connectionId);
        if (connectionId != 0 && options.connection == 0) {
            return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
        }

        if (auto listed = server_->ListConnectionIds(shown); !listed) {
            return listed;
        }

        options.shownConnections = shown.View();
    } else if (connectionId != 0) {
        return out.TryAppend("only the server knows about connections\n");
    }

    NetObjectId id;
    if (auto found = FindNetObject(*world_, side, target, id, out); !found || id.IsNull()) {
        return found;
    }

    String label(NetAllocator());
    if (auto read = ReadActorLabel(*world_, side.RootOf(id), label); !read) {
        return read;
    }

    options.label = label.View();
    // NetWorldReceiver::Settle에 주는 것과 같은 시계다.
    options.nowNs = platform::MonotonicNanoseconds();
    if (side.server != nullptr) {
        if (auto written =
                side.server->Replication().DescribeObject(id, options, NetValueContext{}, out);
            !written) {
            return written;
        }

        const NetServerRpcs* received = server_->ReceivedRpcs();
        return received != nullptr ? received->DescribeStream(id, options, out) : out.Status();
    }

    if (auto written = side.client->Replication().DescribeObject(id, options, out); !written) {
        return written;
    }

    const NetClientRpcs* called = client_ ? client_->CalledRpcs() : nullptr;
    return called != nullptr
               ? called->DescribeStream(id, client_->Session()->Endpoint().NowNs(), out)
               : out.Status();
}

Result<void> NetHost::DescribeWhy(StringView target, uint32 connectionId,
                                  StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || server == nullptr) {
        return out.TryAppend(world_ != nullptr && receiver_ ? OnlyServerText : NoWorldText);
    }

    const uint32 link = server_->ReplicationLinkOf(connectionId);
    if (connectionId != 0 && link == 0) {
        return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
    }

    Array<uint32> shown(NetAllocator());
    if (auto listed = server_->ListConnectionIds(shown); !listed) {
        return listed;
    }

    NetObjectId id;
    if (auto found = FindNetObject(*world_, {.server = server}, target, id, out);
        !found || id.IsNull()) {
        return found;
    }

    const NetActorLabels labels(*world_);
    if (auto written = server->Replication().DescribeWhy(
            id, {.labels = &labels, .connection = link, .shownConnections = shown.View()}, out);
        !written) {
        return written;
    }

    // 판정하는 중이면 위에서 그렇다고만 적었다.
    if (link != 0 && !server->Replication().IsSending()) {
        server_->Views()->Describe(link, id, out);
    }

    return out.Status();
}

Result<void> NetHost::DescribeScope(uint32 connectionId, StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || server == nullptr) {
        return out.TryAppend(world_ != nullptr && receiver_ ? OnlyServerText : NoWorldText);
    }

    const uint32 link = server_->ReplicationLinkOf(connectionId);
    if (link == 0) {
        return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
    }

    Array<uint32> shown(NetAllocator());
    if (auto listed = server_->ListConnectionIds(shown); !listed) {
        return listed;
    }

    const NetActorLabels labels(*world_);
    return server->Replication().DescribeScope(
        {.labels = &labels, .connection = link, .shownConnections = shown.View()}, out);
}

Result<void> NetHost::DescribeGrid(StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || server == nullptr) {
        return out.TryAppend(world_ != nullptr && receiver_ ? OnlyServerText : NoWorldText);
    }

    Array<uint32> shown(NetAllocator());
    if (auto listed = server_->ListConnectionIds(shown); !listed) {
        return listed;
    }

    const NetActorLabels labels(*world_);
    return server->Replication().DescribeGrid({.labels = &labels, .shownConnections = shown.View()},
                                              out);
}

Result<void> NetHost::DescribeFilters(StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || server == nullptr) {
        return out.TryAppend(world_ != nullptr && receiver_ ? OnlyServerText : NoWorldText);
    }

    return server->Replication().DescribeFilters(out);
}

Result<void> NetHost::DescribeRpcs(StringView name, StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || (server == nullptr && !receiver_)) {
        return out.TryAppend(NoWorldText);
    }

    struct Queues {
        NetObjectTextOptions options;
        const NetServerReplication* sent = nullptr;
        const NetServerRpcs* received = nullptr;
        const NetClientReplication* client = nullptr;
        const NetClientRpcs* called = nullptr;
    } queues;
    Array<uint32> shown(NetAllocator());
    if (server != nullptr) {
        if (auto listed = server_->ListConnectionIds(shown); !listed) {
            return listed;
        }

        queues.options.shownConnections = shown.View();
        queues.sent = &server->Replication();
        queues.received = server_->ReceivedRpcs();
    } else {
        queues.client = &receiver_->Replication();
        queues.called = client_ ? client_->CalledRpcs() : nullptr;
    }

    // 쓰지 못한 것은 out이 기억한다.
    const auto waiting = [](const NetRpcSchema& rpc, StringBuilderBase& text, void* user) noexcept {
        const auto& from = *static_cast<const Queues*>(user);
        const Guid& id = rpc.function->id;
        if (from.sent != nullptr) {
            (void)from.sent->Rpcs().DescribeWaiting(id, from.options, text);
        }

        if (from.received != nullptr) {
            (void)from.received->DescribeWaiting(id, from.options, text);
        }

        if (from.client != nullptr) {
            (void)from.client->DescribeWaitingRpcs(id, text);
        }

        if (from.called != nullptr) {
            (void)from.called->DescribeWaiting(id, text);
        }
    };
    const NetRpcMeter& meter =
        server != nullptr ? queues.sent->RpcMeter() : queues.client->RpcMeter();
    auto described = meter.Describe(name, out, waiting, &queues);
    if (!described && described.Error() == ErrorCode::NotFound) {
        AppendQuoted(out.Append("no RPC of this world starts with "), name);
        out.Append("\n");
        return out.Status();
    }

    return described;
}

Result<void> NetHost::DescribeSchemas(StringBuilderBase& out) noexcept {
    if (NetWorldReplication* server = server_ ? server_->Replication() : nullptr) {
        return ::rocks::net::DescribeSchemas(server->Types().Table(), server->Replication().Store(),
                                             out);
    }

    return receiver_ ? ::rocks::net::DescribeSchemas(receiver_->Types().Table(),
                                                     receiver_->Replication().Store(), out)
                     : out.TryAppend(NoWorldText);
}

Result<void> NetHost::DescribeTraffic(StringView view, uint32 connectionId,
                                      StringBuilderBase& out) noexcept {
    NetTrafficView kind = NetTrafficView::Schemas;
    if (IsSameName(view, "objects")) {
        kind = NetTrafficView::Objects;
    } else if (IsSameName(view, "fields")) {
        kind = NetTrafficView::Fields;
    } else if (!IsSameName(view, "schemas")) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (server == nullptr) {
        return out.TryAppend("only a server with an open world measures its traffic\n");
    }

    const uint32 link = server_->ReplicationLinkOf(connectionId);
    if (connectionId != 0 && link == 0) {
        return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
    }

    return server->Replication().DescribeTraffic(kind, link, out);
}

Result<void> NetHost::DumpState(uint32 connectionId, StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (server == nullptr && !receiver_) {
        return out.TryAppend(NoWorldText);
    }

    StringBuilder<> text(NetAllocator());
    if (server != nullptr) {
        const uint32 link = server_->ReplicationLinkOf(connectionId);
        if (link == 0) {
            return connectionId == 0
                       ? out.TryAppend("a server writes what one connection should have: "
                                       "net.dump_state <connection>\n")
                       : out.TryAppendFormat("connection {} does not receive this world\n",
                                             connectionId);
        }

        if (auto written = server->Replication().DescribeState(link, connectionId, text);
            !written) {
            return written;
        }
    } else if (connectionId != 0) {
        return out.TryAppend("only the server knows about connections\n");
    } else if (auto written = receiver_->Replication().DescribeState(text); !written) {
        return written;
    }

    String path(NetAllocator());
    const auto written = shared_->TryWriteStateFile(
        StringView(server != nullptr ? "server" : "client"), text.View(), path);
    return written ? out.TryAppendFormat("wrote {}\n", path.View())
                   : out.TryAppendFormat("cannot write {}: {}\n", path.View(),
                                         ErrorCodeName(written.Error()));
}

Result<void> NetHost::DescribeAssets(StringBuilderBase& out) noexcept {
    if (world_ != nullptr && server_ && server_->Replication() != nullptr) {
        return out.TryAppend("only a client waits for prefabs to load\n");
    }

    return world_ != nullptr && receiver_ ? receiver_->DescribeAssets(out)
                                          : out.TryAppend(NoWorldText);
}

Result<void> NetHost::DescribeLevels(StringView target, uint32 connectionId,
                                     StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || (server == nullptr && !receiver_)) {
        return out.TryAppend(NoWorldText);
    }

    if (!target.IsEmpty()) {
        Array<ObjectHandle> found(NetAllocator());
        if (auto listed = FindNetLevels(*world_, target, found); !listed) {
            return listed;
        }

        if (found.IsEmpty()) {
            AppendQuoted(out.Append("no level with replicated actors has the name or the key "),
                         target);
            out.Append("\n");
            return out.Status();
        }

        if (found.Size() > 1) {
            out.Append("several levels have this name; give the key of one:\n");
            for (const ObjectHandle level : found) {
                out.AppendFormat("  {}\n", world_->GetLevelNetKey(level));
            }

            return out.Status();
        }

        const NetRosterNumbers numbers{.server =
                                           server != nullptr ? &server->Replication() : nullptr,
                                       .client = receiver_.Get()};
        return DescribeNetRoster(*world_, found[0], numbers, out);
    }

    if (server == nullptr) {
        return connectionId != 0 ? out.TryAppend("only the server knows about connections\n")
                                 : receiver_->DescribeLevels(out);
    }

    NetObjectTextOptions options;
    options.connection = server_->ReplicationLinkOf(connectionId);
    if (connectionId != 0 && options.connection == 0) {
        return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
    }

    Array<uint32> shown(NetAllocator());
    if (auto listed = server_->ListConnectionIds(shown); !listed) {
        return listed;
    }

    options.shownConnections = shown.View();
    return server->DescribeLevels(options, out);
}

Result<void> NetHost::DescribePlayers(uint32 connectionId, StringBuilderBase& out) noexcept {
    NetWorldReplication* server = server_ ? server_->Replication() : nullptr;
    if (world_ == nullptr || (server == nullptr && !receiver_)) {
        return out.TryAppend(NoWorldText);
    }

    const NetRosterNumbers numbers{.server = server != nullptr ? &server->Replication() : nullptr,
                                   .client = receiver_.Get()};
    if (server == nullptr) {
        if (connectionId != 0) {
            return out.TryAppend("only the server knows about connections\n");
        }

        const auto* gameplay = world_->GetSubsystem<GameplayWorldSubsystem>();
        out.Append("this player\n");
        if (auto written = client_ ? client_->DescribeStart(out) : Result<void>::Success();
            !written) {
            return written;
        }

        if (auto written = DescribeNetPlayer(
                *world_,
                gameplay != nullptr ? gameplay->ReceivedPlayerController() : ObjectHandle{},
                numbers, out);
            !written) {
            return written;
        }

        return DescribeNetGameState(*world_, numbers, out);
    }

    if (connectionId != 0 && server_->ReplicationLinkOf(connectionId) == 0) {
        return out.TryAppendFormat("connection {} does not receive this world\n", connectionId);
    }

    Array<uint32> connections(NetAllocator());
    if (auto listed = server_->ListConnectionIds(connections); !listed) {
        return listed;
    }

    for (const uint32 connection : connections) {
        if (connection == 0 || (connectionId != 0 && connection != connectionId)) {
            continue;
        }

        out.AppendFormat("connection {}\n", connection);
        if (auto written = server_->DescribeStart(connection, out); !written) {
            return written;
        }

        if (auto written =
                DescribeNetPlayer(*world_, server_->ControllerOf(connection), numbers, out);
            !written) {
            return written;
        }
    }

    return DescribeNetGameState(*world_, numbers, out);
}

} // namespace rocks::net
