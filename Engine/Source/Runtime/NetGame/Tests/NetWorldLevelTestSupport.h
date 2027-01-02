#pragma once

#include "NetPlacementTestSupport.h"

#include <Core/Containers/Array.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetServerLevels.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldTestFixtures/PlacedActorFixture.h>

// 레벨에 놓인 Actor를 두 World에서 잇는 시험 도구다(Docs/Design/GameNetworking 6f장).
namespace rocks::net::test {

// 저장한 레벨에 든 Actor다.
enum LevelMember : uint32 {
    // PlacedActor: 위치까지 복제한다.
    LevelPlain,
    // FlaggedArmActor: 위치는 복제하지 않는다. 표지를 켠 arm은 배치도 복제한다.
    LevelFlagged,
    // ReplicatedActor: 루트가 없고 score를 복제한다.
    LevelScored,
    // PlacedActor: 복제를 끈 채 놓였다. 복제 필드가 있는 component가 있다.
    LevelDormant,
    // ReplicatedActor: 복제를 끈 채 놓였고 복제할 component가 없다.
    LevelIdle,
    LevelMemberCount
};

// 레벨을 어디에 어떤 레벨로 올리는지다.
struct LevelOpening {
    // 비어 있지 않으면 레벨 인스턴스이고 offset만큼 옮겨 올린다.
    Guid instance{};
    Vec3d offset{};
    int32 cell = NoStreamingCell;
    // 거짓이면 서버에 없는 Level이다(HLOD 셀). key를 받지 않는다.
    bool hasNetKey = true;
    // 권한이 없는 World에도 서버의 콘텐츠를 올린다.
    bool serverContent = false;
};

// 저장한 레벨 하나다. 타입은 만들 때 준 것과 같은 것을 등록한 World면 어디에나 올릴 수 있다.
struct SavedLevel {
    // 저장하기 전에 더 고친다.
    using Edit = void (*)(World& author, SavedLevel& level, ObjectHandle root) noexcept;

    // clientEdit은 서버의 것을 저장한 뒤에 더 고친다. 클라이언트의 콘텐츠만 달라진다.
    // 레벨 하나에 context도 하나다. 같은 World에 올릴 레벨이면 다르게 주어 ID가 겹치지 않게 한다.
    // 편집 World(WorldKind::Editor)에서 저장하면 레벨에 WorldSettings도 있다. settings는 그
    // 클래스다.
    SavedLevel(Allocator& allocator, TypeRegistry& types, Edit edit, Edit clientEdit,
               uint64 context = 1, WorldKind kind = WorldKind::Game, TypeId settings = {}) noexcept;

    // 편입까지만 한다. 실패하면 null이다. 권한이 없는 World에는 클라이언트의 콘텐츠를 올린다.
    ObjectHandle Adopt(World& world, TypeRegistry& types,
                       const LevelOpening& opening = {}) noexcept;
    // 다 올린다. 실패하면 null이다.
    ObjectHandle Open(World& world, TypeRegistry& types, const LevelOpening& opening = {}) noexcept;

    Allocator& allocator;
    Array<uint8> bytes;
    Array<uint8> clientBytes;
    Guid entities[LevelMemberCount];
    // edit이 더한 Actor의 ID를 적어 두는 자리다.
    Guid extra{};
};

// 같은 레벨을 두 World에 올리고 견준다.
struct LevelLink : PlacementLink {
    explicit LevelLink(SavedLevel::Edit edit = nullptr, SavedLevel::Edit clientEdit = nullptr,
                       WorldSaveSource* save = nullptr, const NetServerReplicationDesc& desc = {},
                       WorldKind author = WorldKind::Game) noexcept;

    ObjectHandle OpenServer(const LevelOpening& opening = {}) noexcept {
        serverLevel = saved.Open(Server(), server.types, opening);
        return serverLevel;
    }

    ObjectHandle OpenClient(const LevelOpening& opening = {}) noexcept {
        clientLevel = saved.Open(Client(), client.types, opening);
        return clientLevel;
    }

    void OpenBoth() noexcept {
        CHECK((!OpenServer().IsNull() && !OpenClient().IsNull()));
    }

    // 없거나 없어지는 중이면 null이다.
    ObjectHandle There(uint32 member) noexcept {
        return Server().FindActorByEntityId(saved.entities[member]);
    }

    ObjectHandle Here(uint32 member) noexcept {
        return Client().FindActorByEntityId(saved.entities[member]);
    }

    // 두 쪽의 member가 번호 하나로 이어졌는지다.
    bool IsJoined(uint32 member) noexcept;
    // 서버의 값을 하나씩 바꿔도 이쪽이 따라오는지다. 복제하는 member마다 본다.
    bool Follows(uint32 member) noexcept;

    // serial은 클라이언트가 레벨을 올린 차례다. 1부터 센다.
    NetClientLevelState StateOf(uint32 serial) noexcept {
        return client.receiver->Replication().Levels().StateOf(serial);
    }

    NetLevelLink LinkOf(ObjectHandle level) noexcept {
        return server.Server().Levels().LinkOf(connection, Server().GetLevelNetKey(level));
    }

    usize ActorCount(World& world) noexcept;

    SavedLevel saved;
    ObjectHandle serverLevel;
    ObjectHandle clientLevel;

private:
    int32 score_ = 100;
};

// 레벨의 Actor가 깨어나거나 값을 받을 때 정한 일을 한다. world_fixture::PlacedActor에만 온다.
struct PlacedHook {
    using Act = void (*)(PlacedHook& self, World& world,
                         world_fixture::PlacedActor& actor) noexcept;

    PlacedHook(world_fixture::PlacedActor::Moment when, const Guid& whose, Act what) noexcept
        : moment(when), entity(whose), act(what) {
        world_fixture::PlacedActor::SetHook(&OnMoment, this);
    }

    ~PlacedHook() {
        world_fixture::PlacedActor::SetHook(nullptr, nullptr);
    }

    static Result<void> OnMoment(world_fixture::PlacedActor& actor,
                                 world_fixture::PlacedActor::Moment moment, void* user) noexcept {
        auto& self = *static_cast<PlacedHook*>(user);
        World& world = actor.GetWorld();
        if (moment == self.moment && world.HasAuthority() == self.onServer &&
            world.GetEntityId(actor.Handle()) == self.entity) {
            ++self.calls;
            self.act(self, world, actor);
        }

        return Result<void>::Success();
    }

    world_fixture::PlacedActor::Moment moment;
    Guid entity;
    Act act;
    bool onServer = true;
    uint32 calls = 0;
    // act가 쓴다.
    ObjectHandle target;
};

// Actor를 다시 만들고 옛 자리를 놓는다. 실패하면 null이다. PlacedActor와 그 파생만 된다.
ObjectHandle Regenerate(World& world, Allocator& allocator, ObjectHandle old) noexcept;

// 센 로그에 경고도 오류도 없는지다.
bool IsQuiet(const GameLogCounter& logs) noexcept;

} // namespace rocks::net::test
