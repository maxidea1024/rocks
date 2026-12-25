#pragma once

#include "NetReplicatedTypes.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetObjectHost.h>
#include <World/ActorObserver.h>

namespace rocks::net {

// 클라이언트 World 하나의 복제다(Docs/Design/GameNetworking 6.24절). 서버의 상태를 읽어 World에
// Actor를 만들고 고치고 없앤다. 세션은 모른다. frame과 메시지는 NetClientHost가 넘긴다. 접속이
// 끝나도 World가 끝날 때까지 산다.
//
// 게임 스레드에서만, World의 hook 밖에서 부른다. World보다 먼저 없앤다. 받은 Actor는 World에
// 남는다.
//
// 사용 예:
//   NetWorldReceiver receiver(world);
//   if (auto opened = receiver.TryOpen(desc); !opened) { return opened; }
//   ...
//   // 세션이 State frame을 넘길 때
//   auto read = receiver.ReadState(reader, &stats);
//   // 수신 단계마다 한 번, 받은 것이 없어도
//   receiver.Settle(&stats, nowNs);
class NetWorldReceiver final : private NetObjectHost {
public:
    explicit NetWorldReceiver(World& world) noexcept;
    ~NetWorldReceiver() noexcept;
    NetWorldReceiver(const NetWorldReceiver&) = delete;
    NetWorldReceiver& operator=(const NetWorldReceiver&) = delete;

    // 한 번 부른다. 오류: NetReplicatedTypes::TryBuild와 World::AddActorObserver의 오류,
    // OutOfMemory. 실패하면 없앤다.
    Result<void> TryOpen(const NetClientReplicationDesc& desc) noexcept;

    // NetClientReplication의 같은 이름 함수다. stats가 null이면 세지 않는다.
    Result<void> ReadState(NetBitReader& reader, NetStatBlock* stats) noexcept;
    Result<void> ReadMessage(Span<const uint8> message, NetStatBlock* stats) noexcept;

    // 못 만든 객체와 못 쓴 값을 다시 하고, 받은 켜짐·숨김의 효과를 지금 낸다. nowNs는
    // NetClientReplication::ApplyPending의 것이다. 세션이 끝난 뒤에도 같은 시계여야 한다.
    void Settle(NetStatBlock* stats, uint64 nowNs) noexcept;

    const NetClientReplication& Replication() const noexcept {
        return *replication_;
    }

    // 서버가 이쪽에 만들게 한 Actor의 번호다. 그런 Actor가 아니거나 서버가 놓았으면 null이다.
    NetObjectId Find(ObjectHandle actor) const noexcept;

private:
    struct Received {
        NetObjectId id{};
        // 서버가 놓았지만 World에 적을 메모리가 없었다. 다음 Settle이 다시 한다.
        bool releasing = false;
    };

    Result<void> Spawn(const NetSpawnRequest& request, Span<ObjectHandle> parts) noexcept override;
    Result<NetFinishResult> FinishSpawn(NetObjectId id, ObjectHandle root) noexcept override;
    void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept override;
    Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                        TypeId type) noexcept override;
    Result<void> FinishSubobject(NetObjectId id, ObjectHandle root,
                                 ObjectHandle object) noexcept override;
    void DestroySubobject(NetObjectId id, ObjectHandle root, ObjectHandle object) noexcept override;
    void Detach(NetObjectId id, ObjectHandle root) noexcept override;
    void SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept override;
    void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                       bool owned) noexcept override;
    NetObjectPhase PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept override;
    NetPlacementAnswer PlacementOf(NetObjectId id, ObjectHandle root) const noexcept override;
    bool Place(NetObjectId id, ObjectHandle root) noexcept override;
    bool Hold(NetObjectId id, ObjectHandle root) noexcept override;
    bool UseFinalPlace(NetObjectId id, ObjectHandle root) noexcept override;

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;

    // 만든 Actor를 받은 것으로 적고 parts를 채운다.
    Result<void> Adopt(const NetSpawnRequest& request, ObjectHandle actor,
                       Span<ObjectHandle> parts) noexcept;
    // 이쪽이 없앤다. 게임이 없앤 것으로 알리지 않는다.
    void Discard(ObjectHandle actor) noexcept;
    void Release(ObjectHandle actor) noexcept;
    // object가 서버가 만들게 한 actor의 부분인지다.
    bool IsReceivedPart(ObjectHandle actor, ObjectHandle object) const noexcept;

    // 서버가 놓아 이쪽에 남은 Actor인지다. 그 뒤로 이쪽 코드가 하는 일은 알리지 않는다.
    bool IsReleased(ObjectHandle actor) const noexcept;

    // 서버에 없는 복제 클래스와, 이쪽 코드가 없앤 받은 객체를 타입마다 한 번 알린다.
    void CheckLocal(ObjectHandle actor) noexcept;
    void WarnLocal(ObjectHandle object) noexcept;
    void WarnDestroyed(ObjectHandle object) noexcept;

    World& world_;
    NetReplicatedTypes types_;
    // 받은 Actor다. 서버가 놓거나 없앨 때까지 있다. 이쪽 게임이 먼저 없애도 그렇다.
    HashMap<ObjectHandle, Received> received_;
    // Adopt가 쓰는 자리다.
    Array<NetBasePart> baseParts_;
    // CheckLocal이 쓰는 자리다.
    Array<ObjectHandle> components_;
    // 한 번 알린 타입이다.
    Array<TypeId> toldLocal_;
    Array<TypeId> toldDestroyed_;
    // 놓지 못한 Actor가 있다.
    bool releasing_ = false;
    bool observing_ = false;
    // 위의 것을 쓰므로 맨 뒤다. TryOpen이 만든다.
    UniquePtr<NetClientReplication> replication_;
};

} // namespace rocks::net
