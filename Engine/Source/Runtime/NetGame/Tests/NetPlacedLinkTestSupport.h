#pragma once

#include "NetWorldLevelTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <WorldTestFixtures/PlacedSwitchFixture.h>

// 레벨에 놓인 객체를 가리키는 복제 Actor를 두 World에서 견주는 시험 도구다
// (Docs/Design/GameNetworking 6.58절). 모든 시험이 판 번호의 검사를 켜고 돈다.
namespace rocks::net::test {

enum class Side : uint8 {
    Server,
    Client
};

// 스위치에 저장된 연결이 채울 자리다. index가 음수가 아니면 배열의 원소이고, member가 있으면
// struct의 멤버다.
struct SavedLink {
    StringView field;
    int32 index = -1;
    StringView member{};
};

// 스위치가 놓인 레벨 near와 문이 놓인 레벨 far다. 문은 far의 LevelDormant이고 복제하지 않는다.
struct SwitchLink : PlacementLink {
    static constexpr uint32 DoorCount = 3;

    explicit SwitchLink(bool playing = true, SavedLevel::Edit farEdit = nullptr,
                        SavedLevel::Edit farClientEdit = nullptr) noexcept;

    World& In(Side side) noexcept {
        return side == Side::Server ? Server() : Client();
    }

    TypeRegistry& TypesIn(Side side) noexcept {
        return side == Side::Server ? server.types : client.types;
    }

    // 셀을 올리는 차례대로 올린다: 편입, 연결, 끝났다는 알림. 연결은 모두 문을 가리킨다.
    ObjectHandle OpenNear(Side side, Span<const SavedLink> links = {}) noexcept;
    ObjectHandle OpenFar(Side side) noexcept;
    // 편입까지만 한다.
    ObjectHandle AdoptFar(Side side) noexcept;
    void OpenAll() noexcept;

    ObjectHandle Switch(Side side) noexcept {
        return In(side).FindActorByEntityId(near.extra);
    }

    ObjectHandle Member(Side side, uint32 member) noexcept {
        return In(side).FindActorByEntityId(far.entities[member]);
    }

    ObjectHandle Door(Side side) noexcept {
        return Member(side, LevelDormant);
    }

    world_fixture::PlacedSwitch& Get(Side side) noexcept;
    // 서버의 스위치가 가리키는 것을 바꾼다.
    void Point(ObjectHandle target) noexcept;

    // 클라이언트의 스위치가 가리키는 것이다. 없어진 객체의 handle도 그대로 준다.
    ObjectHandle Target() noexcept {
        return Get(Side::Client).door.Handle();
    }

    // 서버의 객체가 이쪽에서 무엇이어야 하는지다. 없거나 서로 가리킬 수 없으면 null이다.
    ObjectHandle Expected(ObjectHandle there) noexcept;
    // 스위치의 모든 참조가 Expected이고, 두 쪽이 상태를 같은 글로 말하는지다.
    bool Agrees() noexcept;

    // 다 옮긴 뒤 서버의 판 번호와 표시를 검사한다.
    void Sync(uint32 steps = 4) noexcept;

    GameLogCounter logs;
    SavedLevel near;
    SavedLevel far;
};

} // namespace rocks::net::test
