#pragma once

#include <NetReplication/NetMessageSender.h>
#include <NetTransport/NetConnection.h>

namespace rocks::net {

// 복제의 메시지를 한 연결의 신뢰 메시지로 보낸다.
class NetConnectionSender final : public NetMessageSender {
public:
    explicit NetConnectionSender(NetConnection& connection) noexcept : connection_(connection) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message) noexcept override {
        return connection_.TrySendMessage(message);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return connection_.MessageRoom();
    }

private:
    NetConnection& connection_;
};

} // namespace rocks::net
