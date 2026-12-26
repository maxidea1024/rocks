#pragma once

#include "NetComponentWriter.h"
#include "NetOwnerTree.h"
#include "NetPlacementSource.h"
#include "NetPlacementWriter.h"
#include "NetReplicatedTypes.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetServerReplication.h>
#include <World/ActorObserver.h>
#include <World/ActorReplication.h>

namespace rocks::net {

// 서버 World 하나의 복제다(Docs/Design/GameNetworking 6.23절). World의 Actor 알림을 듣고
// NetServerReplication에 등록하고 푼다. 세션은 모른다. 연결은 NetServerHost가 넘긴다.
//
// 게임 스레드에서만 쓴다. World보다 먼저 없앤다. 없앤 뒤에는 World의 알림을 받지 않는다.
//
// 사용 예:
//   NetWorldReplication replication(world, &stats);
//   if (auto opened = replication.TryOpen({}); !opened) { return opened; }
//   auto connection = replication.AddConnection(link.NextPacketNumber());
//   ...
//   // 송신 때마다
//   replication.Prepare();
//   replication.SyncPlayer(connection.Value(), controller, pawn);
//   replication.Capture(tick);
//   replication.SendLargeRecords(connection.Value(), sender);
//   // 그다음 세션의 송신이 WriteState를 부른다
class ROCKS_NETGAME_API NetWorldReplication {
public:
    // stats는 이것보다 오래 산다. 없으면 세지 않는다.
    NetWorldReplication(World& world, NetStatBlock* stats) noexcept;
    ~NetWorldReplication() noexcept;
    NetWorldReplication(const NetWorldReplication&) = delete;
    NetWorldReplication& operator=(const NetWorldReplication&) = delete;

    // 한 번 부른다. 이미 시작한 Actor는 다음 Prepare가 등록한다. 오류:
    // NetReplicatedTypes::TryBuild, NetServerReplication::TryInitialize, World::AddActorObserver의
    // 오류. 실패하면 없앤다.
    Result<void> TryOpen(const NetServerReplicationDesc& desc) noexcept;

    // NetServerReplication의 같은 이름 함수다. 오류: 그 오류와 OutOfMemory.
    Result<uint32> AddConnection(uint64 firstPacket) noexcept;
    void RemoveConnection(uint32 connection) noexcept;

    // 연결의 PlayerController와 그 Pawn이다. 없으면 null이다. 송신마다 부른다. 바뀐 것만 적고,
    // 메모리가 없어 못 적은 것은 다음에 다시 한다.
    void SyncPlayer(uint32 connection, ObjectHandle controller, ObjectHandle pawn) noexcept;

    // 등록한 actor를 이 그룹에 든 연결에만 보낸다. 붙은 것의 배치도 다시 정하므로
    // NetServerReplication의 것 대신 이것을 부른다. 오류: 등록한 Actor가 아니면 NotFound,
    // NetServerReplication::SetObjectGroup의 오류.
    Result<void> SetObjectGroup(ObjectHandle actor, NetGroupId group) noexcept;

    // 못 한 등록과 알림이 오지 않는 소유 변경을 처리한다. Capture 앞에 부른다.
    void Prepare() noexcept;
    // 움직인 Actor의 배치를 쓰고 바뀐 상태를 읽는다. 소유와 조종을 적은 뒤에 부른다. 실패해도 담긴
    // 것은 보낼 수 있다.
    void Capture(uint32 serverTick) noexcept;
    // 등록한 객체의 1/portion에서 표시 없이 바뀐 필드를 찾아 알린다(net.debug.verify_dirty). 0이면
    // 하지 않는다. Capture 뒤에 부른다.
    void VerifyDirty(uint32 portion) noexcept;

    // 등록하지 않은 actor가 왜 복제되지 않는지 한 구절로 쓴다(net.object).
    void WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept;

    void SendLargeRecords(uint32 connection, NetMessageSender& sender) noexcept;
    bool WriteState(uint32 connection, NetPacketWriter& packet) noexcept;

    NetServerReplication& Replication() noexcept {
        return replication_;
    }

    const NetReplicatedTypes& Types() const noexcept {
        return types_;
    }

    const NetOwnerTree& Owners() const noexcept {
        return owners_;
    }

    const NetComponentWriter& Components() const noexcept {
        return componentStates_;
    }

private:
    // 연결 하나에 마지막으로 적은 값이다.
    struct PlayerLink {
        ObjectHandle controller{};
        NetObjectId pawn{};
    };

    static void OnActor(void* context, World& world, const ActorNotice& notice) noexcept;

    NetValueContext Context() const noexcept;
    // actor의 등록을 World가 바라는 대로 맞춘다. 등록한 것이면 거르기만 다시 적는다.
    void SyncActor(ObjectHandle actor) noexcept;
    void Register(ObjectHandle actor) noexcept;
    void Unregister(ObjectHandle actor) noexcept;
    // 등록을 풀고 NetTransform과 상태 객체를 놓는다. 등록하지 않은 것이면 아무것도 하지 않는다.
    void EndObject(ObjectHandle actor) noexcept;
    void StopObject(ObjectHandle actor) noexcept;
    void OnEnding(ObjectHandle actor) noexcept;
    // 모든 component를 SyncComponent로 맞추고 게임이 더한 객체 가운데 아직 없는 것을 더한다.
    // 클래스가 선언한 component의 상태 객체를 메모리가 없어 만들지 못했으면 거짓이다. 다음
    // Prepare가 다시 한다.
    bool SyncParts(ObjectHandle actor, NetObjectId object) noexcept;
    // component와 그 상태 객체(NetComponentState)를 지금 설정대로 더하거나 뺀다. 둘은 같은 패스에
    // 더한다. 메모리가 없어 못 했으면 거짓이다.
    bool SyncComponent(ObjectHandle actor, NetObjectId object, ObjectHandle component) noexcept;
    void AddPart(ObjectHandle actor, NetObjectId object, ObjectHandle part) noexcept;
    void RemovePart(ObjectHandle part) noexcept;
    // 부분 하나를 더하지 못했다. 다시 하면 될 수 있으면 다음 Prepare가 하게 하고 참이다. 아니면 한
    // 번 알린다.
    bool NoteRefusal(ObjectHandle actor, ObjectHandle part, ErrorCode error) noexcept;
    // 복제 필드가 있는데 표에 없는 타입을 한 번 알린다.
    void ReportUnlisted(const TypeLease& type) noexcept;
    // World의 Actor를 모두 다시 맞춘다.
    void Sweep() noexcept;
    NetObjectFilter FilterOf(const ActorReplication& settings) noexcept;
    // 등록할 수 없는 자리의 Actor면 한 번 알리고 참이다.
    bool IsUnsupported(ObjectHandle actor) noexcept;
    // 부분 하나를 뺀 까닭을 아직 알리지 않았는지다. 기억할 메모리가 없으면 다음에도 참이다.
    bool IsFirstRefusal(ObjectHandle part) noexcept;

    World& world_;
    NetStatBlock* stats_;
    NetReplicatedTypes types_;
    NetServerReplication replication_;
    NetPlacementSource placementSource_;
    NetPlacementWriter placements_;
    NetComponentWriter componentStates_;
    NetOwnerTree owners_;
    // 연결 번호 - 1의 자리다.
    Array<PlayerLink> players_;
    Array<NetBasePart> baseParts_;
    // SyncParts가 쓰는 자리다.
    Array<ObjectHandle> components_;
    // 등록에 실패해 복제하지 않는 Actor와 그 오류다. Actor가 끝나거나 다시 해 볼 때까지다.
    HashMap<ObjectHandle, ErrorCode> refused_;
    // 한 번 알린 것이다.
    Array<uint32> toldPrefabs_;
    Array<TypeId> toldTypes_;
    Array<ObjectHandle> toldParts_;
    // 메모리가 없어 못 한 등록이 있다. 다음 Prepare가 모두 훑는다.
    bool sweep_ = true;
    bool observing_ = false;
    bool captureFailed_ = false;
    bool verifyFailed_ = false;
    bool toldPlaced_ = false;
    bool toldCustom_ = false;
};

} // namespace rocks::net
