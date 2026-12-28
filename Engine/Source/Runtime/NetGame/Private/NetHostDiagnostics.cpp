#include <NetGame/NetHost.h>

#include "NetClientHost.h"
#include "NetHostShared.h"
#include "NetPlayerText.h"
#include "NetRosterText.h"
#include "NetServerHost.h"
#include "NetWorldReceiver.h"

#include <Base/Compiler.h>
#include <Core/Text/NumberText.h>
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
// net.rpcs(8.19절).
// 읽기만 하고 게임 코드를 부르지 않는다.
namespace rocks::net {
namespace {

// 이름에 맞는 Actor를 이만큼만 보인다.
constexpr usize MaxListedActors = 16;

constexpr StringView NoWorldText = "no replicated world is open\n";

// ASCII 대소문자를 가리지 않는다.
bool IsSameName(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() && left.StartsWith(right);
}

bool HasName(World& world, ObjectHandle actor, StringView name) noexcept {
    const auto type = world.Objects().AcquireType(world.Access(), actor);
    if (type && IsSameName(NetTypeName(type.Value()), name)) {
        return true;
    }

#if ROCKS_WITH_EDITOR_DATA
    const auto labelled = world.With<Actor>(
        actor, [name](Actor& value) noexcept { return IsSameName(value.Label(), name); });
    return labelled && labelled.Value();
#else
    return false;
#endif
}

// "#12.3", "12.3", "12"다. generation이 없으면 -1이다.
bool ParseObjectId(StringView text, uint32& index, int32& generation) noexcept {
    const usize start = text.StartsWith("#") ? 1 : 0;
    const StringView digits = text.SliceBytes(start, text.ByteCount() - start);
    const usize dot = digits.Find(".");
    const auto number = TryParseUInt64(dot == IndexNone ? digits : digits.SliceBytes(0, dot));
    if (!number || number.Value() > NetObjectId::MaxIndex) {
        return false;
    }

    index = static_cast<uint32>(number.Value());
    generation = -1;
    if (dot == IndexNone) {
        return true;
    }

    const auto after = TryParseUInt64(digits.SliceBytes(dot + 1, digits.ByteCount() - dot - 1));
    if (!after || after.Value() > NumericLimits<uint8>::Max()) {
        return false;
    }

    generation = static_cast<int32>(after.Value());
    return true;
}

// 두 쪽 가운데 열려 있는 복제다.
struct Side {
    NetWorldReplication* server = nullptr;
    const NetWorldReceiver* client = nullptr;

    NetObjectId IdAt(uint32 index) const noexcept {
        return server != nullptr ? server->Replication().IdAt(index)
                                 : client->Replication().IdAt(index);
    }

    NetObjectId Find(ObjectHandle actor) const noexcept {
        return server != nullptr ? server->Replication().Find(actor) : client->Find(actor);
    }

    ObjectHandle RootOf(NetObjectId id) const noexcept {
        if (server == nullptr) {
            return client->Replication().Find(id);
        }

        const Span<const NetObjectPart> parts = server->Replication().Parts(id);
        return parts.IsEmpty() ? ObjectHandle{} : parts[0].object;
    }

    void WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept {
        if (server != nullptr) {
            server->WhyNotReplicated(actor, out);
        } else {
            client->WhyNotReplicated(actor, out);
        }
    }
};

// 번호와 클래스, 표시 이름을 한 줄에 쓴다. 줄은 끝내지 않는다.
Result<void> AppendActor(World& world, ObjectHandle actor, NetObjectId id,
                         StringBuilderBase& out) noexcept {
    String label(NetAllocator());
    if (auto read = ReadActorLabel(world, actor, label); !read) {
        return read;
    }

    if (id.IsNull()) {
        out.Append("-");
    } else {
        AppendObjectId(out, id);
    }

    const auto type = world.Objects().AcquireType(world.Access(), actor);
    out.AppendFormat(" {}", type ? NetTypeName(type.Value()) : StringView("(gone)"));
    if (!label.IsEmpty()) {
        AppendQuoted(out.Append(" "), label.View());
    }

    return out.Status();
}

} // namespace

Result<void> NetHost::DescribeObject(StringView target, uint32 connectionId,
                                     StringBuilderBase& out) noexcept {
    const Side side{.server = server_ ? server_->Replication() : nullptr,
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
    uint32 index = 0;
    int32 generation = -1;
    // 묶은 것은 수로 보여도 이름이다.
    const bool quoted = target.ByteCount() >= 2 && target.StartsWith("\"") && target.EndsWith("\"");
    const StringView name = quoted ? target.SliceBytes(1, target.ByteCount() - 2) : target;
    if (!quoted && ParseObjectId(target, index, generation)) {
        id = side.IdAt(index);
        if (id.IsNull()) {
            return out.TryAppendFormat("no object uses number {}\n", index);
        }

        if (generation >= 0 && generation != id.Generation()) {
            out.AppendFormat("#{}.{} is gone; the number is used again\n", index, generation);
        }
    } else {
        Array<ObjectHandle> found(NetAllocator());
        usize count = 0;
        auto failed = ErrorCode::None;
        world_->ForEachActor([&](ObjectHandle actor) noexcept {
            if (!HasName(*world_, actor, name)) {
                return;
            }

            ++count;
            if (count <= MaxListedActors) {
                if (auto pushed = found.TryPushBack(actor); !pushed) {
                    failed = pushed.Error();
                }
            }
        });

        if (failed != ErrorCode::None) {
            return Result<void>::Failure(failed);
        }

        if (count == 0) {
            out.Append("no actor has the name or the class ");
            AppendQuoted(out, name);
            out.Append("\n");
            return out.Status();
        }

        if (count > 1) {
            for (const ObjectHandle actor : found) {
                if (auto written = AppendActor(*world_, actor, side.Find(actor), out); !written) {
                    return written;
                }

                out.Append("\n");
            }

            if (count > found.Size()) {
                out.AppendFormat("{} more\n", count - found.Size());
            }

            return out.Status();
        }

        id = side.Find(found[0]);
        if (id.IsNull()) {
            if (auto written = AppendActor(*world_, found[0], id, out); !written) {
                return written;
            }

            side.WhyNotReplicated(found[0], out.Append(" is not replicated: "));
            out.Append("\n");
            return out.Status();
        }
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
