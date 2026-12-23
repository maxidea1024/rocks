#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetGame/NetHostTypes.h>
#include <NetGame/NetPlayer.h>
#include <NetSession/NetSessionServer.h>
#include <Object/ObjectRefs.h>

namespace rocks {
class GameInstance;
class World;
struct MapDesc;
} // namespace rocks

namespace rocks::net {

struct NetHostShared;

// 서버 쪽 NetHost다: 세션 하나와 로그인한 접속자들(Docs/Design/GameNetworking 5.11.2절). 첫 World를
// 열 때 듣기 시작해 엔진이 끝날 때까지 산다.
class NetServerHost final : private NetSessionServerHandler {
public:
    explicit NetServerHost(NetHostShared& shared) noexcept;
    ~NetServerHost() noexcept;

    NetServerHost(const NetServerHost&) = delete;
    NetServerHost& operator=(const NetServerHost&) = delete;

    // 첫 World면 듣기 시작하고, 다음부터는 접속자에게 알릴 월드를 바꾼다. 오류:
    // NetSessionServer::TryInitialize·TrySetWorld의 것, 고정 스텝이 tick rate로 맞지 않으면
    // InvalidArgument, 확인하지 않는 서버가 금지됐으면 PermissionDenied.
    Result<void> TryOpenWorld(World& world, const MapDesc& map) noexcept;

    // 접속자를 모두 내보내고 World를 놓는다. World는 이미 끝났다.
    void CloseWorld(GameInstance& game, World& world) noexcept;

    // World가 있으면 그 tick에서, 없으면 OnInstanceTick에서 부른다.
    void Receive(GameInstance& game) noexcept;
    void Send() noexcept;

    bool IsListening() const noexcept {
        return listening_;
    }

    NetSessionServer& Session() noexcept {
        return session_;
    }

    uint32 PlayerCount() const noexcept {
        return static_cast<uint32>(players_.Size());
    }

    ObjectHandle PlayerAt(uint32 index) const noexcept {
        return index < players_.Size() ? players_[index].player.Handle() : ObjectHandle{};
    }

private:
    struct Entry {
        RootRef<NetPlayer> player;
        uint32 connectionId = 0;
        // 연결이 닫혔다. 로그아웃은 다음에 객체를 파괴할 수 있을 때 한다.
        bool left = false;
    };

    Result<void> ApproveJoin(NetSessionPlayer& player, StringBuilderBase& reason) noexcept override;
    void DescribeServer(NetServerStatus& status) noexcept override;
    void OnPlayerReady(NetSessionPlayer& player) noexcept override;
    void OnPlayerLeft(NetSessionPlayer& player) noexcept override;

    Result<void> TryListen(World& world, const MapDesc& map) noexcept;
    Result<void> LoginPlayer(NetSessionPlayer& player) noexcept;
    void RemoveEntry(ObjectHandle player) noexcept;
    void RemoveLeftPlayers(GameInstance& game) noexcept;
    void HandleSocketFailure(ErrorCode error) noexcept;
    void UpdateTick() noexcept;
    void RecordTickStats() noexcept;

    NetHostShared& shared_;
    NetAuthNone unverified_;
    NetSessionServer session_;
    // 로그인하는 중인 사람까지다.
    Array<Entry> players_{NetAllocator()};
    World* world_ = nullptr;
    // 세션이 콜백을 부르는 동안만 있다.
    GameInstance* game_ = nullptr;
    // 앞 World들이 실행한 고정 스텝 수다.
    uint64 tickBase_ = 0;
    NetTick tick_{1};
    // 통계에 이미 더한 값이다.
    NetTickStats recordedTicks_;
    bool listening_ = false;
};

} // namespace rocks::net
