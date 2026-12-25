#pragma once

#include "../Private/NetWorldReceiver.h"
#include "NetWorldReplicationTestSupport.h"

#include <NetTransport/NetPacketWriter.h>

// 세션 없이 서버 World와 클라이언트 World를 잇는 시험 도구다(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test {

// ReplicatedActor의 값이다. 쓰면 바뀐 것으로 표시한다.
void SetScore(World& world, ObjectHandle actor, int32 score) noexcept;
int32 ScoreOf(World& world, ObjectHandle actor) noexcept;

// 권한이 없는 World 하나와 그 받는 쪽이다. 복제가 쓰는 메모리는 ServerWorld와 함께 실패한다.
struct ClientWorld {
    explicit ClientWorld(bool playing = true) noexcept;
    ~ClientWorld();

    void Frame() noexcept;

    ObjectHandle Find(NetObjectId id) const noexcept {
        return receiver->Replication().Find(id);
    }

    // part는 NetClientReplication::StateOf의 순서다. 없거나 만들지 못했으면 null이다.
    ObjectHandle FindPart(NetObjectId id, uint32 part) const noexcept {
        const NetStateRef ref = receiver->Replication().StateOf(id, part);
        return ref.IsValid() ? receiver->Replication().Store().Object(ref) : ObjectHandle{};
    }

    // World에 있고 파괴를 기다리지 않는지다.
    bool IsLive(ObjectHandle actor) const noexcept {
        return world->HasActor(actor) && !world->IsPendingDestroy(actor);
    }

    bool HasAuthority(ObjectHandle actor) noexcept;

    SystemAllocator allocator;
    // World의 객체와 장부를 실패시킨다.
    rocks::test::NFailAllocator objects{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    UniquePtr<NetWorldReceiver> receiver;
    // 이 클라이언트의 시각이다. Frame마다 한 frame만큼 간다.
    uint64 nowNs = 0;
};

// 서버와 클라이언트 World, 그 사이의 연결 하나다.
struct WorldLink {
    explicit WorldLink(bool playing = true) noexcept;

    // 서버의 지금 상태를 모두 옮기고 클라이언트의 수신 단계를 돈다. 메모리가 없어 읽지 못한 패킷은
    // 잃은 것으로 하고 거짓이다.
    bool Exchange() noexcept;

    // 서버와 클라이언트가 frame 하나씩 돌고 옮긴다.
    bool Step() noexcept;

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        return client.Find(server.Find(actor));
    }

    ServerWorld server;
    ClientWorld client;
    uint32 connection = 0;
    // Exchange가 만난, 메모리가 아닌 오류다.
    ErrorCode error = ErrorCode::None;

private:
    uint64 packet_ = 0;
};

} // namespace rocks::net::test
