#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <NetGame/NetHostTypes.h>
#include <NetReplication/NetInterest.h>
#include <NetReplication/NetObjectId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class StringBuilderBase;
class World;
} // namespace rocks

namespace rocks::net {

class NetServerReplication;

// 접속자마다 어디를 보는지와 거리와 무관하게 받을 것을 정해 NetInterest에 넣는다
// (Docs/Design/GameNetworking 7.16절). NetServerHost가 World마다 하나 두고, 복제보다 먼저 없앤다.
// 게임 스레드에서만 쓴다. 연결은 NetServerReplication의 번호다.
//
// 보는 자리는 카메라가 보는 대상(전환 중이면 떠나는 것도)과 조종하는 Pawn이다. 둘 다 없으면 마지막
// 자리다. 그래서 죽고 다시 태어나는 사이에 둘레가 없어지지 않는다. 게임이 더한 것은 언제나 따로
// 든다.
//
// 사용 예:
//   views.TryAddConnection(link);
//   ...
//   views.Sync(link, controller, player.Id()); // 송신마다, 판정 앞
//   auto camera = views.Add(link, securityCamera);
class NetServerViews {
public:
    // replication과 lastView는 이것보다 오래 산다. lastView는 마지막으로 준 NetViewId다.
    NetServerViews(World& world, NetServerReplication& replication, uint64& lastView) noexcept;
    NetServerViews(const NetServerViews&) = delete;
    NetServerViews& operator=(const NetServerViews&) = delete;

    // 앞 연결이 쓰던 번호면 그 자리를 비운다. 오류: OutOfMemory.
    Result<void> TryAddConnection(uint32 connection) noexcept;
    // 없는 연결이면 아무것도 하지 않는다.
    void RemoveConnection(uint32 connection) noexcept;

    // 이 연결의 시점과 고정, 먼저 보낼 시점 대상을 지금 것으로 바꾼다. shown은 로그에 적을 번호다.
    void Sync(uint32 connection, ObjectHandle controller, uint32 shown) noexcept;

    // 마지막 Sync가 정한 시점이 어디서 왔는지와, id의 묶음을 고정했으면 그 까닭을 여러 줄로
    // 쓴다(net.why). id가 거리나 필터로 거르는 것이 아니면 쓰지 않는다. 쓰지 못한 것은 out이
    // 기억한다.
    void Describe(uint32 connection, NetObjectId id, StringBuilderBase& out) const noexcept;

    // NetHost의 AddView, SetView, RemoveView다. 연결이 0이면 NotFound다.
    Result<NetViewId> Add(uint32 connection, ObjectHandle actor) noexcept;
    Result<NetViewId> Add(uint32 connection, const Vec3d& place) noexcept;
    Result<void> Set(NetViewId view, ObjectHandle actor) noexcept;
    Result<void> Set(NetViewId view, const Vec3d& place) noexcept;
    void Remove(NetViewId view) noexcept;

private:
    // 카메라가 보는 대상, 떠나는 대상, 조종하는 Pawn이다.
    static constexpr uint32 MaxOwnViews = 3;

    // 시점이나 고정한 객체가 무엇인지다.
    enum class From : uint8 {
        Target,
        Outgoing,
        Pawn,
        Base, // Pawn이 딛고 선 것. 고정만 한다
        Origin,
        Last,
        Added,
    };

    struct Added {
        NetViewId id{};
        // null이면 place다. 아니면 place는 마지막으로 읽은 자리다.
        ObjectHandle actor{};
        Vec3d place{};
    };

    struct Connection {
        bool isUsed = false;
        // 볼 자리가 없다고 알렸다.
        bool isTold = false;
        InlineArray<Added, NetMaxAddedViews> added;
        // 마지막으로 보던 자리와, 그때의 PlayerController::StreamingOriginCount다.
        InlineArray<Vec3d, MaxOwnViews> last;
        uint32 originCount = 0;
        // NetInterest에 넣은 것의 차례대로 그 까닭이다.
        InlineArray<From, NetMaxInterestViews> viewsFrom;
        // 고정한 객체의 자리다. 0이면 없다. PinsFrom의 차례다.
        uint32 pins[NetMaxInterestPins] = {};
    };

    static constexpr From PinsFrom[] = {From::Pawn, From::Target, From::Outgoing, From::Base};
    static_assert(sizeof(PinsFrom) / sizeof(PinsFrom[0]) <= NetMaxInterestPins);

    // PlayerController에서 읽은 것이다.
    struct Viewer {
        ObjectHandle target{};
        ObjectHandle outgoing{};
        ObjectHandle pawn{};
        // 조종하는 Pawn이 딛고 선 Actor다.
        ObjectHandle base{};
        bool hasOrigin = false;
        Vec3d origin{};
        uint32 originCount = 0;
    };

    static StringView NameOf(From from) noexcept;
    Connection* Find(uint32 connection) noexcept;
    Added* Find(NetViewId view) noexcept;
    Viewer Read(ObjectHandle controller) const noexcept;
    bool IsAlive(ObjectHandle actor) const noexcept;
    // actor의 눈의 자리다. 자리가 없거나 유한하지 않으면 거짓이다.
    bool ReadEyes(ObjectHandle actor, Vec3d& place) const noexcept;
    // actor를 볼 수 있는지다. 오류: NetHost::AddView의 것.
    Result<Vec3d> CheckActor(ObjectHandle actor) const noexcept;
    Result<NetViewId> Add(uint32 connection, const Added& view) noexcept;

    World& world_;
    NetServerReplication& replication_;
    uint64& lastView_;
    // 연결 번호 - 1의 자리다.
    Array<Connection> connections_;
};

} // namespace rocks::net
