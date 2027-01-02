#pragma once

#include <NetSession/NetSessionMessages.h>
#include <NetTransport/NetConnection.h>

// 세션의 메시지가 비밀 표시를 빠뜨리지 않게 하는 한 길이다(Docs/Design/GameNetworking 7.64절).
// NetSession은 NetConnection::TrySendMessage를 직접 부르지 않는다.
namespace rocks::net {

// 종류 byte로 시작하는 접속 메시지를 보낸다. 오류는 NetConnection::TrySendMessage와 같다.
inline Result<uint32> TrySendSessionMessage(NetConnection& connection,
                                            Span<const uint8> message) noexcept {
    const bool isSecret = !message.IsEmpty() && IsNetSecretMessageKind(message[0]);
    return connection.TrySendMessage(message, {.isSecret = isSecret});
}

// OnMessage가 받은 메시지의 표시가 그 종류의 것과 같은지다.
inline bool HasExpectedSecrecy(const NetConnection& connection,
                               Span<const uint8> message) noexcept {
    return connection.IsMessageSecret() == IsNetSecretMessageKind(message[0]);
}

} // namespace rocks::net
