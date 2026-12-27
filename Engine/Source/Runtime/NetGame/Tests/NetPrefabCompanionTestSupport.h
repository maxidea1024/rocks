#pragma once

#include "NetPrefabTestSupport.h"

// 스스로 복제하지 않지만 prefab과 함께 클라이언트에도 생기는 Actor를 시험하는
// 도구다(Docs/Design/GameNetworking 6.59절의 "딸린 Actor").
namespace rocks::net::test {

inline constexpr usize MaxCrew = 5;
inline constexpr Guid Crew{0x4e505245'46414210ull, 1};

// prefab의 루트 하나다. 모두 PlacedActor이고 서로 100 cm씩 떨어져 있다.
struct CrewMember {
    static constexpr uint32 Free = 0xFFFF'FFFF;

    bool replicated = false;
    // 붙을 구성원이다. 그것의 arm에 붙는다. 자기보다 앞의 것이어야 한다.
    uint32 parent = Free;
    StringView socket{};
    bool createOnClients = true;
    NetFilterKind filter = NetFilterKind::Always;
};

// Actor::Replication()의 값을 바꾼다.
void WriteReplicationFlag(World& world, ObjectHandle actor, StringView field, bool value) noexcept;
void WriteFilter(World& world, ObjectHandle actor, NetFilterKind filter) noexcept;

// 시험이 만든, 없어지는 중이 아닌 Actor의 수다. World가 스스로 두는 것은 세지 않는다.
usize CountPlaced(World& world) noexcept;

// component를 다른 것에 상대 값 그대로 붙이거나 뗀다. 고리가 되면 거짓이다.
bool AttachPart(World& world, ObjectHandle component, ObjectHandle parent) noexcept;
void DetachPart(World& world, ObjectHandle component) noexcept;

// prefab 하나와 그것으로 만든 인스턴스 하나다. 구성원의 번호는 지은 차례다.
struct CrewLink : PrefabLink {
    using PrefabLink::PrefabLink;

    // 지어서 두 쪽에 놓는다.
    void Build(Span<const CrewMember> members, const Guid& prefab = Crew) noexcept;
    // 지은 것을 서버에서 만든다.
    void Launch(const SpawnPrefabParams& params = {}, const Guid& prefab = Crew) noexcept;
    // Build, Launch, Settle이다.
    void Open(Span<const CrewMember> members) noexcept;

    ObjectHandle There(usize index) const noexcept {
        return crew[index];
    }

    ObjectHandle Here(usize index) noexcept {
        return Remote(crew[index]);
    }

    NetObjectId IdOf(usize index) noexcept {
        return server.Find(crew[index]);
    }

    bool IsCompanion(usize index) noexcept {
        return server.Server().IsCompanion(IdOf(index));
    }

    // 두 쪽에 살아 있는지다.
    bool IsJoined(usize index) noexcept {
        return client.IsLive(Here(index));
    }

    // 딸린 것이 이쪽에 있고, 이쪽의 것이고, 서버와 같은 것에 같은 socket으로 붙어 같은 월드 자리에
    // 있는지다. 서버의 부모가 이쪽에 없거나 받는 연결이 다를 수 있으면, 그렇지 않은 가장 가까운
    // 조상에 붙은 것이 맞다.
    bool IsPlaced(usize index) noexcept;
    // 자리는 견주지 않는다. actor는 이 prefab의 것이 아니어도 된다.
    bool HasSameParent(ObjectHandle actor) noexcept;
    // 등록된 딸린 actor를 받는 연결이 지금 붙은 곳의 것과 같은지다. 따를 것이 아직 등록되지
    // 않았거나 없으면 견주지 않고 참이다.
    bool HasLeadersAudience(ObjectHandle actor) noexcept;

    ObjectHandle crew[MaxCrew];
    // 짓는 World의 것이다. 다른 클라이언트에도 놓을 때 쓴다.
    ObjectHandle authored[MaxCrew];
    usize size = 0;
    // HasSameParent가 받는 연결이 다를 수 있어 지나친, 등록된 조상의 수다.
    uint32 apart = 0;
};

// 같은 prefab을 갖고 뒤늦게 붙는 클라이언트다.
struct LateCrewClient {
    explicit LateCrewClient(CrewLink& link) noexcept;

    // 서버의 지금 상태를 모두 받는다.
    void Receive(uint32 steps = 3) noexcept;

    ObjectHandle Here(usize index) noexcept {
        return other.Remote(link.There(index));
    }

    bool Has(usize index) noexcept {
        return other.client.IsLive(Here(index));
    }

    CrewLink& link;
    OtherClient other;
    PrefabShelf shelf;
};

} // namespace rocks::net::test
