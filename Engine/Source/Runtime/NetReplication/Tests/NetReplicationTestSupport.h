#pragma once

#include "NetValueTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerReplication.h>
#include <NetTransport/NetFrameReader.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

// 권한 쪽과 받는 쪽을 World와 세션 없이 잇는 시험 도구다(Docs/Design/GameNetworking 6.17절).
// 구현은 NetReplicationTestSupport.cpp에 있다.
namespace rocks::net::test {

struct ReplicationTypes {
    ReplicationTypes() noexcept;

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration bindings;
    TypeRegistrationToken childToken{}; // ReplicatedWriterChild
    NetSchemaCache schemas;
    NetSchemaTable table;
};

// Registry만으로 객체를 만든다. subobject는 언제나 ReplicatedWriter다.
class RegistryHost final : public NetObjectHost {
public:
    RegistryHost(ObjectRegistry& registry, Allocator& allocator) noexcept;

    Result<void> Spawn(const NetSpawnRequest& request, Span<ObjectHandle> parts) noexcept override;
    void FinishSpawn(NetObjectId id, ObjectHandle root) noexcept override;
    void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept override;

    // 게임이 스스로 없앤 것처럼 한다.
    void Lose(ObjectHandle root) noexcept;

    ObjectRegistry& registry;
    ObjectAccessContext access;
    bool failSpawn = false;
    uint32 spawned = 0;
    uint32 finished = 0;
    uint32 destroyed = 0;
    NetDestroyReason lastReason = NetDestroyReason::Reset;
    bool lastOwned = false;

private:
    struct Made {
        explicit Made(Allocator& allocator) noexcept : parts(allocator) {
        }

        ObjectHandle root{};
        Array<RootRef<Object>> parts;
    };

    Allocator& allocator_;
    Array<Made> made_;
};

struct ServerSide {
    explicit ServerSide(ReplicationTypes& types,
                        const NetServerReplicationDesc& desc = {}) noexcept;

    template <class T>
    RootRef<T> Make() noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        CHECK(created);
        return created ? Move(created.Value()) : RootRef<T>();
    }

    // 시험은 한 스레드이고 root가 객체를 붙들므로 빌린 뒤에도 주소를 쓴다.
    template <class T>
    T& Get(const RootRef<T>& root) noexcept {
        auto borrow = registry.Resolve<T>(access, root.Handle());
        CHECK(borrow);
        return *borrow.Value().Get().Value();
    }

    void Pass() noexcept;
    // setter가 없는 필드를 쓴 뒤에 부른다.
    void Mark(ObjectHandle object, StringView field) noexcept;

    PlainReferences references;
    NetStatBlock stats;
    NetValueContext context{};
    ObjectRegistry registry;
    ObjectAccessContext access;
    NetServerReplication replication;
    uint32 tick = 0;
};

struct ClientSide {
    explicit ClientSide(ReplicationTypes& types, const NetClientReplicationDesc& desc = {},
                        Allocator* objects = nullptr) noexcept;

    // 이 번호의 부분이다. 없으면 null이다.
    template <class T>
    T* Get(NetObjectId id, usize part = 0) noexcept {
        const NetStateRef ref = replication.StateOf(id, part);
        if (!ref.IsValid() || replication.Store().Object(ref).IsNull()) {
            return nullptr;
        }

        auto borrow = registry.Resolve<T>(host.access, replication.Store().Object(ref));
        return borrow ? borrow.Value().Get().Value() : nullptr;
    }

    PlainReferences references;
    NetStatBlock stats;
    NetValueContext context{};
    ObjectRegistry registry;
    RegistryHost host;
    NetClientReplication replication;
};

inline constexpr usize TestPacketBytes = 320;
// 실제 연결은 거의 모든 패킷 앞에 Ack를 싣는다. 시험 패킷도 다른 frame(Ping)으로 시작한다.
inline constexpr usize TestLeadingBytes = 9;
inline constexpr usize TestLedgerItems = 4096;

struct TestPacket {
    uint8 body[1200]{};
    usize bytes = 0;
    NetPacketItem items[NetMaxPacketItems]{};
    usize itemCount = 0;
    uint64 number = 0;
    bool more = false;

    Span<const uint8> Body() const noexcept {
        return Span<const uint8>(body, bytes);
    }
};

// 패킷 하나를 만든다. 보낼 것이 없으면 bytes가 0이다.
void WritePacket(ServerSide& server, uint32 connection, TestPacket& packet,
                 usize capacity = TestPacketBytes, usize ledgerItems = TestLedgerItems) noexcept;

// 받는 쪽에 넣는다. 오류가 없으면 None이다.
ErrorCode ReadPacket(ClientSide& client, Span<const uint8> body) noexcept;

void Resolve(ServerSide& server, uint32 connection, const TestPacket& packet,
             bool delivered) noexcept;

// 한 패스에 보낼 것을 모두 보내고 모두 도착시킨다. 보낸 패킷 수를 돌려준다.
uint32 Deliver(ServerSide& server, ClientSide& client, uint32 connection,
               usize capacity = TestPacketBytes) noexcept;

// 받는 쪽의 객체 집합과 보이는 상태가 권한 쪽의 그 연결 몫과 같은지다. ownerOnly는 objects와
// 나란하고, 비었으면 모두 Always다.
bool HasConverged(ServerSide& server, ClientSide& client, uint32 connection,
                  Span<const NetObjectId> objects, Span<const bool> ownerOnly = {}) noexcept;

} // namespace rocks::net::test
