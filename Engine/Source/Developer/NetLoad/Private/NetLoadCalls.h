#pragma once

#include <NetBots/NetBot.h>
#include <NetReplication/NetRpcRawStream.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

class NetHost;

// 봇 하나가 자기 Pawn(NetLoadCaller)의 Server RPC를 부른다(Docs/Design/GameNetworking 7.58절).
// 봇은 상태를 풀지 않으므로 어느 객체를 부를지는 같은 프로세스의 서버에서 읽는다.
class NetLoadCalls final : public NetBotFeed {
public:
    // 봇의 Pawn을 찾는다. 서버가 그것을 다 보내지 않았거나 봇이 자기 것인 줄 아직 모르면 거짓이고
    // 다음 tick에 다시 부른다. link는 그 봇의 복제 연결 번호다.
    bool TryOpen(NetHost& host, uint32 link, Span<const ObjectHandle> pawns) noexcept;

    bool IsOpen() const noexcept {
        return stream_.IsOpen();
    }

    // 오류: NetRpcRawStream::TryCall의 것.
    Result<void> TryCall(int32 value, bool isReliable) noexcept;

    bool WriteFrames(NetPacketWriter& packet) noexcept override {
        return stream_.WriteFrames(packet);
    }

    void OnPacketFate(const NetPacketFate& fate) noexcept override {
        stream_.OnPacketFate(fate);
    }

private:
    NetRpcRawStream stream_;
    // NetLoadCaller의 RPC 번호다.
    uint32 reliable_ = 0;
    uint32 unreliable_ = 0;
};

} // namespace rocks::net
