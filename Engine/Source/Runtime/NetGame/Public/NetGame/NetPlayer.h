#pragma once

#include <Gameplay/Player.h>

namespace rocks::net {

// 이 서버에 접속한 사람 하나다(Docs/Design/GameNetworking 5.3절, UE UNetConnection의 UPlayer 몫).
// 클라이언트가 월드를 로드했을 때 NetHost가 만들고, 나가면 로그아웃시킨 뒤 놓는다. 이름과 계정,
// 접속 옵션은 JoinInfo다.
//
// 엔진 Registry 객체라 Borrow 범위에서만 쓴다. 간직하려면 handle을 쓴다.
//
// 사용 예(GameDirector::PostLogin):
//   auto connection = gameInstance.WithPlayer<net::NetPlayer>(player, [](net::NetPlayer& value)
//       noexcept { return value.ConnectionId(); });
ROCKS_CLASS()
class ROCKS_NETGAME_API NetPlayer : public Player {
    ROCKS_GENERATED_BODY()

public:
    explicit NetPlayer(Allocator& allocator) noexcept;
    virtual ~NetPlayer() noexcept;

    // 진단 명령(net.conn 3)과 로그에 보이는 연결 번호다. 연결이 닫힌 뒤에는 0이다.
    uint32 ConnectionId() const noexcept {
        return connectionId_;
    }

    bool IsConnected() const noexcept {
        return connectionId_ != 0;
    }

private:
    friend class NetServerHost;

    ROCKS_NATIVE() uint32 connectionId_ = 0;
};

} // namespace rocks::net
