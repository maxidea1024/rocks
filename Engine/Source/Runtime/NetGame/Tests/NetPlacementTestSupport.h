#pragma once

#include "NetWorldReceiverTestSupport.h"

#include <NetGame/NetTransform.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/PlacedActorFixture.h>

// 위치와 붙이기의 복제를 시험하는 도구다(Docs/Design/GameNetworking 6d장).
namespace rocks::net::test {

// 0.1 cm로 줄인 값의 허용 차이와, 줄인 회전이 팔 길이만큼 벌어지는 월드 자리의 허용 차이다(cm).
inline constexpr double LocalTolerance = 0.06;
inline constexpr double WorldTolerance = 1.0;

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept;
ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept;
Transform RelativeOf(World& world, ObjectHandle component) noexcept;
Vec3d LocationOf(World& world, ObjectHandle actor) noexcept;
Vec3d VelocityOf(World& world, ObjectHandle actor) noexcept;
bool IsNear(const Vec3d& left, const Vec3d& right, double tolerance) noexcept;

// 루트의 상대 자리를 바꾼다. 붙어 있지 않으면 월드 자리다.
void MoveActor(World& world, ObjectHandle actor, const Vec3d& location) noexcept;
// 월드 자리로 순간이동한다. 아래에 붙은 것도 순간이동한 것으로 적힌다.
void TeleportActor(World& world, ObjectHandle actor, const Vec3d& location) noexcept;
// 루트를 component의 socket에 상대 값을 지키며 붙인다.
void AttachActor(World& world, ObjectHandle actor, ObjectHandle component,
                 StringView socket = {}) noexcept;
// 루트를 월드 자리를 지키며 뗀다.
void DetachActor(World& world, ObjectHandle actor) noexcept;

// PlacedActor의 선언 subobject다. 다른 Actor면 null이다.
ObjectHandle BaseOf(World& world, ObjectHandle actor) noexcept;
ObjectHandle ArmOf(World& world, ObjectHandle actor) noexcept;
ObjectHandle MountOf(World& world, ObjectHandle actor) noexcept;

// component의 상대 자리를 바꾸고, 상대 값을 지키며 붙이고, 월드 자리를 지키며 뗀다.
void MoveComponent(World& world, ObjectHandle component, const Vec3d& location) noexcept;
void AttachComponent(World& world, ObjectHandle component, ObjectHandle parent,
                     StringView socket = {}) noexcept;
void DetachComponent(World& world, ObjectHandle component) noexcept;
Vec3d ComponentLocationOf(World& world, ObjectHandle component) noexcept;
// Component::SetReplicated다.
void FlagComponent(World& world, ObjectHandle component, bool replicated = true) noexcept;
// 시작한 PlacedArm이나 PlacedMount를 parent에 붙여 더한다. parent가 null이면 붙이지 않는다.
// PlacedMount는 표지가 없어도 복제한다.
ObjectHandle AddArm(World& world, ObjectHandle actor, ObjectHandle parent,
                    const Vec3d& location = {}, bool replicated = true) noexcept;
ObjectHandle AddMount(World& world, ObjectHandle actor, ObjectHandle parent,
                      const Vec3d& location = {}) noexcept;

// 등록한 Actor의 NetTransform에 쓴 배치다.
NetPlacement PlacementOf(ServerWorld& server, ObjectHandle actor) noexcept;

// 배치를 견줄 수 있는 두 World다.
struct PlacementLink : WorldLink {
    using WorldLink::WorldLink;

    ObjectHandle Add(TypeId type = {}) noexcept;

    Result<void> SetFollows(ObjectHandle actor, bool follows) noexcept;

    // 서버 component의 짝이다. 이쪽에 없거나 가리킬 수 없는 것이면 null이다.
    ObjectHandle RemoteOf(ObjectHandle component) noexcept;

    // 받은 Actor의 부모·socket·상대 값·크기·월드 자리·속도가 서버와 같고 서버가 옮기는 것인지다.
    // 서버가 가리킬 수 없는 데 붙은 것이면 월드 자리만 견준다.
    bool Matches(ObjectHandle actor) noexcept;

    // 복제하는 component가 이쪽에도 있고, 켜짐·보임과 (루트가 아니고 배치를 보내면) 부모·socket·
    // 상대 값·월드 자리가 같고 서버가 옮기는 것인지다. 서버의 바로 위 부모가 이쪽에 없으면 이쪽에
    // 있는 가장 가까운 조상에 붙은 것이 맞고, 상대 값 대신 월드 자리로 견준다.
    bool MatchesPart(ObjectHandle component) noexcept;

    // 손실 없이 frame을 몇 번 돌린다.
    void Settle(uint32 steps = 3) noexcept;

    World& Server() noexcept {
        return *server.world;
    }

    World& Client() noexcept {
        return *client.world;
    }
};

} // namespace rocks::net::test
