#pragma once

#include "../Private/NetWorldReceiver.h"
#include "NetWorldReplicationTestSupport.h"

#include <Core/Math/RandomStream.h>
#include <NetReplication/NetServerLevels.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetReliableChannel.h>
#include <TestSupport/Test.h>

// 세션 없이 서버 World와 클라이언트 World를 잇는 시험 도구다(Docs/Design/GameNetworking 6.24절).
namespace rocks::net::test {

// object의 필드 하나를 바뀐 것으로 표시한다. field는 선언한 이름이다.
void MarkField(World& world, ObjectHandle object, StringView field) noexcept;

// ReplicatedActor의 값이다. 쓰면 바뀐 것으로 표시한다.
void SetScore(World& world, ObjectHandle actor, int32 score) noexcept;
int32 ScoreOf(World& world, ObjectHandle actor) noexcept;

// 권한이 없는 World 하나와 그 받는 쪽이다. 복제가 쓰는 메모리는 ServerWorld와 함께 실패한다.
struct ClientWorld {
    // subsystems는 World가 끝날 때까지 있어야 한다.
    explicit ClientWorld(bool playing = true, Span<const WorldSubsystemType> subsystems = {},
                         WorldTypes set = WorldTypes::Fixtures) noexcept;
    ~ClientWorld();

    // 받기를 새로 연다. 아직 받은 것이 없을 때 부른다.
    void Open(const NetClientReplicationDesc& desc) noexcept;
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

    bool IsLiveComponent(ObjectHandle component) const noexcept {
        auto state = world->GetComponentState(component);
        return state && state.Value() != ComponentState::PendingDestroy;
    }

    bool HasAuthority(ObjectHandle actor) noexcept;

    // 받는 것 없이, 멈추지 않고 이만큼 돈다. nowNs를 한 번에 옮기면 멈춘 것이다.
    void Elapse(uint64 ns) noexcept;

    SystemAllocator allocator;
    // World의 객체와 장부를 실패시킨다.
    rocks::test::NFailAllocator objects{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    WorldTypeSet typeSet;
    NamePool names{allocator};
    UniquePtr<World> world;
    UniquePtr<NetWorldReceiver> receiver;
    // 이 클라이언트의 시각이다. Frame마다 한 frame만큼 간다.
    uint64 nowNs = 0;
};

// 같은 서버에 붙은 또 하나의 클라이언트다. 잃지 않는다.
struct OtherClient {
    explicit OtherClient(ServerWorld& server, Span<const WorldSubsystemType> subsystems = {},
                         WorldTypes set = WorldTypes::Fixtures) noexcept;

    // 서버가 마지막으로 담은 상태를 옮기고 수신 단계를 돈다.
    void Receive() noexcept;

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        return client.Find(server.Find(actor));
    }

    ServerWorld& server;
    ClientWorld client;
    uint32 connection = 0;
    // 신뢰 메시지(큰 레코드와 레벨)도 주고받는다.
    bool takesMessages = false;

private:
    uint64 packet_ = 0;
};

// 서버의 신뢰 메시지를 바로 읽힌다.
class DirectMessages final : public NetMessageSender {
public:
    DirectMessages(ClientWorld& client, Allocator& allocator) noexcept
        : client_(client), delivered(allocator) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions&) noexcept override {
        const auto read = client_.receiver->ReadMessage(message, nullptr);
        if (!read) {
            error = read.Error();
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        CHECK(delivered.TryPushBack(++next_));
        return Result<uint32>::Success(next_);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return NetMessageRoom{.now = NetMaxReliableMessageBytes,
                              .largest = NetMaxReliableMessageBytes};
    }

private:
    ClientWorld& client_;
    uint32 next_ = 0;

public:
    Array<uint32> delivered;
    ErrorCode error = ErrorCode::None;
};

// 클라이언트가 알리는 레벨을 바로 읽힌다.
class DirectReports final : public NetMessageSender {
public:
    DirectReports(ServerWorld& server, uint32 connection) noexcept
        : server_(server), connection_(connection) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions&) noexcept override {
        NetFrameOutcome read = NetFrameOutcome::Retry;
        // 메모리가 모자라면 서버가 반영한 데부터 같은 메시지를 다시 읽는다.
        for (uint32 round = 0; round < 3 && read == NetFrameOutcome::Retry; ++round) {
            read = server_.Server().Levels().ReadReport(connection_, message, nullptr);
        }

        CHECK(read == NetFrameOutcome::Accepted);
        return Result<uint32>::Success(++next_);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return NetMessageRoom{.now = NetMaxReliableMessageBytes,
                              .largest = NetMaxReliableMessageBytes};
    }

private:
    ServerWorld& server_;
    uint32 connection_;
    uint32 next_ = 0;
};

// 도착할지 아직 모르는 패킷 하나다.
struct HeldPacket {
    uint8 body[NetMaxBodyBytes]{};
    NetPacketWriter writer{Span<uint8>(body), 64};
};

// 서버와 클라이언트 World, 그 사이의 연결 하나다.
struct WorldLink {
    // subsystems는 두 World가 모두 쓴다. save는 서버의 것이다.
    explicit WorldLink(bool playing = true, Span<const WorldSubsystemType> subsystems = {},
                       WorldSaveSource* save = nullptr, const NetServerReplicationDesc& desc = {},
                       WorldTypes set = WorldTypes::Fixtures) noexcept;

    // 서버의 지금 상태를 모두 옮기고 클라이언트의 수신 단계를 돈다. 메모리가 없어 읽지 못한 패킷은
    // 잃은 것으로 하고 거짓이다.
    bool Exchange() noexcept;

    // 서버와 클라이언트가 frame 하나씩 돌고 옮긴다.
    bool Step() noexcept;

    // 서버의 지금 상태를 패킷 하나에 담아 둔다. 서버는 간 것으로 안다. 들지 못한 것이 있으면
    // 참이다.
    bool HoldSome(HeldPacket& packet) noexcept;
    // HoldSome과 같고 모두 들어야 한다.
    void Hold(HeldPacket& packet) noexcept;
    // 담아 둔 패킷이 도착하거나 사라진다. 메모리가 없어 읽지 못했으면 사라진 것으로 하고
    // 거짓이다. 클라이언트의 수신 단계는 돌지 않는다. 뒤에 담은 것이나 큰 메시지가 이미
    // 도착했으면 사라져야 한다. 늦은 패킷은 전송 계층이 버린다.
    bool Resolve(HeldPacket& packet, bool arrives) noexcept;

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        return client.Find(server.Find(actor));
    }

    ServerWorld server;
    ClientWorld client;
    uint32 connection = 0;
    // Exchange가 만난, 메모리가 아닌 오류다.
    ErrorCode error = ErrorCode::None;
    // 거짓이면 신뢰 메시지가 어느 쪽으로도 가지 않는다. 늦는 것을 흉내 낸다.
    bool sendsMessages = true;
    // 정하면 Exchange의 패킷을 이 비율(%)로 잃는다.
    RandomStream* loss = nullptr;
    uint32 lossPercent = 0;

private:
    uint64 packet_ = 0;
};

} // namespace rocks::net::test
