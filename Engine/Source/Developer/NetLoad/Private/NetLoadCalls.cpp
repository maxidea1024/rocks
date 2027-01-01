#include "NetLoadCalls.h"

#include <Core/Move.h>
#include <NetGame/NetHost.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {

bool NetLoadCalls::TryOpen(NetHost& host, uint32 link, Span<const ObjectHandle> pawns) noexcept {
    const NetServerReplication& replication = *host.ServerReplication();
    for (const ObjectHandle pawn : pawns) {
        const NetObjectId id = replication.Find(pawn);
        if (id.IsNull() || replication.OwnerOf(id) != link) {
            continue;
        }

        const NetRpcPeer peer = replication.RpcPeerOf(link, id);
        if (peer.state != NetRecordState::Present || !peer.owned || !peer.roleConfirmed) {
            return false;
        }

        SharedPtr<const NetTypeSchema> type =
            replication.Table().At(replication.Parts(id)[0].schema);
        const Span<const NetRpcSchema> rpcs = type->Rpcs();
        // 물려받은 것이 앞이므로 NetLoadCaller의 것이 남는다.
        for (uint32 rpc = 0; rpc < rpcs.Size(); ++rpc) {
            if (rpcs[rpc].Net().target == RpcTarget::Server) {
                (rpcs[rpc].Net().reliable ? reliable_ : unreliable_) = rpc;
            }
        }

        stream_.Open({.object = id,
                      .stream = peer.stream,
                      .worldEpoch = replication.WorldEpoch(),
                      .indexBits = replication.IndexBits(),
                      .type = Move(type)});
        return true;
    }

    return false;
}

Result<void> NetLoadCalls::TryCall(int32 value, bool isReliable) noexcept {
    const void* const arguments[] = {&value};
    return stream_.TryCall(isReliable ? reliable_ : unreliable_, arguments);
}

} // namespace rocks::net
