#pragma once

#include "NetReplicationTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetServerLevels.h>

// 레벨에 놓인 객체의 시험 도구다(Docs/Design/GameNetworking 6.60절). 두 쪽이 같은 레벨을 저마다
// 올리고, 메시지가 도착하는 때는 시험이 정한다.
namespace rocks::net::test {

// 레벨의 구성원 하나다. 차례를 3으로 나눈 나머지마다 구성이 다르다: Writer, Writer 부분이 있는
// Inventory, References.
struct LevelMember {
    RootRef<reflection_fixture::ReplicatedWriter> writer;
    RootRef<reflection_fixture::ReplicatedInventory> inventory;
    RootRef<reflection_fixture::ReplicatedReferences> references;
    // 명단의 차례나 추가 객체의 번호다(EntityOf).
    uint32 entity = 0;

    ObjectHandle Root() const noexcept {
        return !inventory.Handle().IsNull()    ? inventory.Handle()
               : !references.Handle().IsNull() ? references.Handle()
                                               : writer.Handle();
    }
};

// 권한 쪽이 올린 레벨이다.
struct ServerLevel {
    explicit ServerLevel(Allocator& allocator) noexcept : members(allocator), lates(allocator) {
    }

    NetServerLevelId id{};
    uint64 key = 0;
    Array<LevelMember> members;
    // AddLate로 켠 것이다. 명단에 있던 것은 members가 쥔다.
    Array<LevelMember> lates;
};

struct LevelOptions {
    uint32 members = 4;
    uint64 hash = 0x1234;
    // 거짓이면 시험이 Publish한다.
    bool publish = true;
    // 저장된 그대로라고 할 구성원의 bit다.
    uint32 untouched = 0;
    // null이 아니면 인스턴스로 이 자리에 올렸다.
    const NetLevelPlace* place = nullptr;
};

class LevelRig {
public:
    explicit LevelRig(ReplicationTypes& types,
                      const NetServerReplicationDesc& desc = {.maxObjects = 256},
                      const NetClientReplicationDesc& clientDesc = {}) noexcept;

    static Guid KeyOf(uint64 key) noexcept {
        return Guid{0x4c56, key};
    }

    // 레벨 안의 객체 ID다. 명단에 없는 것은 100부터 쓴다.
    static Guid EntityOf(uint64 key, uint32 entity) noexcept {
        return Guid{key, uint64{entity} + 1};
    }

    static Span<const TypeId> PartsOf(uint32 member) noexcept;

    // 권한 쪽이 레벨을 올린다. 오류면 null이고 아무것도 남지 않는다. 구성원은 모두 등록한다.
    ServerLevel* TryOpen(uint64 key, const LevelOptions& options = {}) noexcept;
    // 메모리가 모자라지 않은 시험이 쓴다.
    ServerLevel& Open(uint64 key, const LevelOptions& options = {}) noexcept;
    ServerLevel* FindOpen(uint64 key) noexcept;
    void Shut(uint64 key) noexcept;

    // 명단에 없는 객체(entity ≥ 100)나 구성원의 복제를 켠다.
    NetObjectId AddLate(ServerLevel& level, uint32 entity) noexcept;
    LevelMember MakeMember(uint32 member) noexcept;

    // 받는 쪽의 복제에만 알린다. 객체는 만들지 않는다.
    uint32 Announce(uint64 key, const LevelOptions& options = {}) noexcept;
    // 받는 쪽이 레벨을 올린다. 번호를 돌려준다. 메모리가 모자라면 0이다.
    uint32 TryLoad(uint64 key, const LevelOptions& options = {}) noexcept;
    uint32 Load(uint64 key, const LevelOptions& options = {}) noexcept;
    // 받는 쪽 레벨에 명단에 없는 객체를 더한다.
    ObjectHandle Place(uint64 key, uint32 serial, uint32 entity) noexcept;
    void Unload(uint32 serial) noexcept;

    // 받는 쪽이 보고한다.
    void Report(bool settled = true) noexcept {
        client.replication.Levels().SendReports(up, settled);
    }

    // 가장 앞의 보고 하나를 권한 쪽이 처리한다. 없으면 거짓이다.
    bool HearReport() noexcept;
    // 권한 쪽이 한 패스를 열고 메시지를 보낸다. 패킷은 보내지 않는다.
    void Speak(bool mayFail = false) noexcept;
    // 가장 앞의 메시지 하나를 받는 쪽이 처리한다. 없으면 거짓이다.
    bool HearMessage() noexcept;
    // 보낼 패킷을 모두 보내고 도착시킨다. 패킷의 수를 돌려준다.
    uint32 PassPackets(usize capacity = TestPacketBytes) noexcept;
    // 모두 주고받기를 되풀이한다.
    void Exchange(uint32 rounds = 6) noexcept;

    // guest의 받는 쪽이 이 서버의 다른 연결이 되어 주고받는다. guest의 서버는 쓰지 않는다.
    void ExchangeWith(LevelRig& guest, uint32 guestConnection, uint32 rounds = 6) noexcept;

    // 받는 쪽이 올렸고 묶은 레벨의 객체와 plain의 객체가 두 쪽에서 같고, 그 밖에는 없다. 받는 쪽이
    // 갖지 않은 추가 객체는 번호도 없어야 한다.
    bool HasConverged() noexcept;

    // 이 레벨 구성원의 받는 쪽 루트다.
    ObjectHandle Placed(uint32 serial, uint32 member) const noexcept {
        return client.host.FindPlaced(NetPlacedObject{.level = serial, .member = member});
    }

    NetLevelLink LinkOf(uint64 key) const noexcept {
        return server.replication.Levels().LinkOf(connection, KeyOf(key));
    }

    NetClientLevelState StateOf(uint32 serial) const noexcept {
        return client.replication.Levels().StateOf(serial);
    }

    NetObjectId IdOf(uint64 key, uint32 member) noexcept;
    NetRecordState RecordOf(NetObjectId id) const noexcept {
        return server.replication.RecordState(connection, id);
    }

    ReplicationTypes& types;
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    TestMessages up;
    TestMessages down;
    Array<UniquePtr<ServerLevel>> levels;
    // 레벨에 없는 객체다. HasConverged가 함께 본다.
    Array<NetObjectId> plain;

private:
    struct Loaded {
        uint64 key = 0;
        uint32 serial = 0;
    };

    bool IsPlacedHere(const ServerLevel& level, uint32 entity) const noexcept;

    // 레벨마다 마지막에 올린 번호다.
    Array<Loaded> loaded_;
};

} // namespace rocks::net::test
