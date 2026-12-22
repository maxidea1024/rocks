#include <NetSession/NetServerStatus.h>
#include <NetSession/NetSessionServer.h>
#include <NetSession/NetSessionStats.h>

#include "NetSessionLog.h"

namespace rocks::net {

bool NetSessionServer::OnRawDatagram(NetEndpoint& endpoint, const NetAddress& address,
                                     Span<const uint8> datagram, uint64 receiveTimeNs) noexcept {
    uint64 nonce = 0;
    if (!ReadStatusQuery(datagram, nonce)) {
        return false;
    }

    NetStatBlock& stats = endpoint.Stats().Host();
    stats.Add(StatQueryRecv);
    // prefix를 먼저 본다. 한 곳의 홍수가 전체 몫을 쓰지 못한다.
    if (!queryLimiter_.Take(address, receiveTimeNs) ||
        !queryBudget_.Take(receiveTimeNs, queryLimits_.perSecond, queryLimits_.perSecond)) {
        stats.Add(StatQueryLimited);
        return true;
    }

    NetServerStatus status;
    status.instance = instance_;
    status.schemaHash = schemaHash_;
    status.contentHash = contentHash_;
    status.publicKey = endpoint.PublicKey();
    status.tickRate = tickRate_;
    status.players = SeatCount();
    status.maxPlayers = limits_.maxPlayers;
    status.requiresPassword = auth_->RequiresPassword();
    status.name = serverName_.View();
    status.worldName = worldName_.View();
    status.buildId = buildId_.View();
    handler_->DescribeServer(status);
    uint8 buffer[NetMaxDatagramBytes];
    auto written = TryWriteStatusReply(nonce, status, Span<uint8>(buffer));
    if (!written) {
        // 게임이 채운 글이 규칙에 어긋난다. 질의마다 되풀이하지 않는다.
        if (!statusErrorLogged_) {
            Log::Warning(LogNetSession, "The server status is invalid: {Error}",
                         ErrorCodeName(written.Error()));
            statusErrorLogged_ = true;
        }

        return true;
    }

    if (endpoint.TrySendRaw(address, Span<const uint8>(buffer, written.Value()))) {
        stats.Add(StatQueryAnswered);
    }

    return true;
}

} // namespace rocks::net
