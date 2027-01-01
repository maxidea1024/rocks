#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetTransport/NetReliableChannel.h>

namespace rocks::net {

// NetConnection::TrySendMessage로 보내는 길이다.
class NetMessageSender {
public:
    // 순번을 돌려준다. 복제가 보내는 도중에 불리므로 이 안에서 그 복제의 바꾸는 함수를 부르면
    // Fatal이다. 연결이 닫혀도 RemoveConnection은 돌아온 뒤에 부른다.
    //
    // options의 쪽지는 WantsNotes가 참일 때만 준다.
    virtual Result<uint32> TrySendMessage(Span<const uint8> message,
                                          const NetMessageOptions& options) noexcept = 0;

    // 캡처에 남길 쪽지를 받는지다(NetConnection::WantsMessageNotes).
    virtual bool WantsNotes() const noexcept {
        return false;
    }

    // NetConnection::MessageRoom이다. 규칙은 TrySendMessage와 같다. 이보다 큰 메시지를 넣어 연결이
    // 닫히는 일이 없게 먼저 묻는다.
    virtual NetMessageRoom MessageRoom() const noexcept = 0;

protected:
    ~NetMessageSender() = default;
};

} // namespace rocks::net
