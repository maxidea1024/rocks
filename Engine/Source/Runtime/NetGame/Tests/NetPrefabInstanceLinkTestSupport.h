#pragma once

#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedHolderFixture.generated.h>
#include <stdio.h>

// prefab의 루트끼리 가리키는 참조를 시험하는 도구다(Docs/Design/GameNetworking 6.59절 "인스턴스
// 안의 참조").
namespace rocks::net::test::instance_link {

using world_fixture::ExpandedReferenceProbe;
using world_fixture::PlacedActor;
using world_fixture::ReplicatedHolderComponent;

inline constexpr CrewMember Truck{.replicated = true};
// 0번과 1번은 스스로 복제하고 2번은 0번에, 3번은 2번에 붙은 딸린 것이다.
constexpr CrewMember Mixed[] = {Truck, Truck, {.parent = 0}, {.parent = 2}};
inline constexpr CrewMember Trucks[] = {Truck, Truck, Truck};
// Aim이 대상을 가리키게 하는 자리의 수다. door는 복제하는 필드이고 나머지는 아니다.
inline constexpr usize LinksPerHolder = 6;

// actor의 T component다. 없으면 null이다.
template <class T>
ObjectHandle PartOf(World& world, ObjectHandle actor) noexcept {
    ObjectHandle found;
    CHECK(world.With<Actor>(actor, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            if (world.With<T>(component, [](T&) noexcept {})) {
                found = component;
            }
        }
    }));
    return found;
}

inline ObjectHandle ProbeOf(World& world, ObjectHandle actor) noexcept {
    return PartOf<ExpandedReferenceProbe>(world, actor);
}

// 살아 있는 Actor나 component의 handle이다. 아니면 null이다. 없어진 것의 옛 handle은 필드에 남을 수
// 있다.
inline ObjectHandle LiveOrNull(World& world, ObjectHandle object) noexcept {
    auto state = world.GetComponentState(object);
    const bool live = (state && state.Value() != ComponentState::PendingDestroy) ||
                      (world.HasActor(object) && !world.IsPendingDestroy(object));
    return live ? object : ObjectHandle{};
}

struct InstanceLink : CrewLink {
    using CrewLink::CrewLink;

    // 짓는 World에서 holder의 자리들이 target과 그 arm을 가리키게 한다.
    void Aim(usize holder, usize target) noexcept {
        World& world = Source();
        const ObjectHandle arm = ArmOf(world, authored[target]);
        const WeakObjectRef<Object> toActor(authored[target]);
        const WeakObjectRef<Object> toArm(arm);
        auto probe = world.AddComponent<ExpandedReferenceProbe>(authored[holder]);
        REQUIRE(probe);
        REQUIRE(
            world.With<ExpandedReferenceProbe>(probe.Value(), [&](ExpandedReferenceProbe& value) {
                value.single = toActor;
                value.locked = toArm;
                value.link.target = toArm;
                CHECK((value.list.TryPushBack(toArm) && value.list.TryPushBack(toActor)));
            }));
        REQUIRE(world.With<PlacedActor>(authored[holder], [&](PlacedActor& value) noexcept {
            value.door = WeakObjectRef<Actor>(authored[target]);
        }));
        aims[holder] = static_cast<uint32>(target);
    }

    // 짓는 World의 holder에 target을 가리키는 복제 component를 더한다.
    void AimPart(usize holder, usize target) noexcept {
        World& world = Source();
        const WeakObjectRef<Object> toActor(authored[target]);
        auto part = world.AddComponent<ReplicatedHolderComponent>(authored[holder]);
        REQUIRE(part);
        REQUIRE(world.With<ReplicatedHolderComponent>(
            part.Value(), [&](ReplicatedHolderComponent& value) noexcept {
                value.aim = toActor;
                value.memo = toActor;
                CHECK(value.SetReplicated(true));
            }));
    }

    // Aim까지 마친 것을 두 쪽에 다시 놓는다.
    void Republish() noexcept {
        Publish(Crew, Span<const ObjectHandle>(authored, size));
    }

    // 스스로 복제하지 않는 필드 가운데 world에서 holder가 target을 바르게 가리키는 수다. 살아 있는
    // 다른 것을 가리키면 100을 더한다.
    static uint32 Filled(World& world, ObjectHandle holder, ObjectHandle target) noexcept {
        const ObjectHandle arm = target.IsNull() ? ObjectHandle{} : ArmOf(world, target);
        uint32 filled = 0;
        const auto see = [&](const WeakObjectRef<Object>& slot, ObjectHandle wanted) noexcept {
            const ObjectHandle held = LiveOrNull(world, slot.Handle());
            filled += held.IsNull() ? 0 : held == wanted ? 1 : 100;
        };
        CHECK(world.With<ExpandedReferenceProbe>(ProbeOf(world, holder),
                                                 [&](ExpandedReferenceProbe& value) noexcept {
                                                     see(value.single, target);
                                                     see(value.locked, arm);
                                                     see(value.link.target, arm);
                                                     CHECK(value.list.Size() == 2);
                                                     if (value.list.Size() == 2) {
                                                         see(value.list[0], arm);
                                                         see(value.list[1], target);
                                                     }
                                                 }));
        return filled;
    }

    static ObjectHandle DoorOf(World& world, ObjectHandle holder) noexcept {
        auto door = world.With<PlacedActor>(
            holder, [](PlacedActor& value) noexcept { return value.door.Handle(); });
        CHECK(door);
        return door ? LiveOrNull(world, door.Value()) : ObjectHandle{};
    }

    void PointDoor(usize holder, ObjectHandle target) noexcept {
        REQUIRE(Server().With<PlacedActor>(There(holder), [&](PlacedActor& value) noexcept {
            value.door = WeakObjectRef<Actor>(target);
        }));
        MarkField(Server(), There(holder), StringView("door"));
    }

    // client가 받은 것마다, 가리키는 것도 받았으면 모두 이어졌고 아니면 모두 비었는지다. find는
    // 구성원의 그쪽 handle을 준다.
    template <typename Find>
    bool Agrees(World& world, Find&& find) noexcept {
        bool same = true;
        for (usize index = 0; index < size; ++index) {
            const ObjectHandle holder = find(index);
            if (aims[index] == Nothing || holder.IsNull() || world.IsPendingDestroy(holder)) {
                continue;
            }

            ObjectHandle target = find(aims[index]);
            target = !target.IsNull() && world.IsPendingDestroy(target) ? ObjectHandle{} : target;
            const uint32 filled = Filled(world, holder, target);
            const uint32 expected = target.IsNull() ? 0 : static_cast<uint32>(LinksPerHolder - 1);
            if (filled != expected) {
                printf("  member %u: %u links filled, expected %u\n", static_cast<uint32>(index),
                       filled, expected);
                same = false;
            }
        }

        return same;
    }

    bool AgreesHere() noexcept {
        return Agrees(Client(), [this](usize index) noexcept {
            const ObjectHandle here = Here(index);
            return client.IsLive(here) ? here : ObjectHandle{};
        });
    }

    static constexpr uint32 Nothing = 0xFFFF'FFFF;
    uint32 aims[MaxCrew] = {Nothing, Nothing, Nothing, Nothing, Nothing};
};

// client의 연결이 holders개의 것뿐인지다. door는 서버의 값이 정하므로 대상이 온 뒤에 버린다. 만들
// 때 대상이 이미 있었으면 번호를 받기 전에 채운 것이라 다음에 볼 때까지 남는다.
inline bool HasLinksOf(World& client, usize holders) noexcept {
    const usize count = client.EntityLinkCount();
    const bool fits = count >= holders * (LinksPerHolder - 1) && count <= holders * LinksPerHolder;
    if (!fits) {
        printf("  %u links for %u holders\n", static_cast<uint32>(count),
               static_cast<uint32>(holders));
    }

    return fits;
}

} // namespace rocks::net::test::instance_link
