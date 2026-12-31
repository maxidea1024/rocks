#include "NetInterestTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 가만히 붙어 있는 것은, 그것이 붙은 Actor를 받는 연결이 바뀌면 배치와 묶음을 다시 정해야
// 한다(Docs/Design/GameNetworking 7.46절). 스스로 움직이지 않았으므로 World가 알려 주지 않는다.
namespace rocks::net::test::net_audience_follow_tests_file {

namespace {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;

// 시험이 등록해 새 revision으로 바꿀 수 있는 타입이다. 모듈의 타입은 토큰을 얻을 수 없다.
class LateCarrier final : public PlacedActor {
    ROCKS_NATIVE_TYPE(LateCarrier, PlacedActor, 0x51c7f0a94be3d826ull, 0xa8396de2407f1bc5ull)

public:
    explicit LateCarrier(Allocator& allocator) noexcept : PlacedActor(allocator) {
    }
};

// 복제 필드가 있어야 타입을 다시 읽을 때 메모리가 든다.
class LateMount final : public PlacedMount {
    ROCKS_NATIVE_TYPE(LateMount, PlacedMount, 0x2e94b7d1c05fa863ull, 0xd37a41e8569c0bf2ull)

public:
    explicit LateMount(Allocator& allocator) noexcept : PlacedMount(allocator) {
    }
};

// carrier에 rider가, rider의 arm에 guest가 붙어 있다.
struct Convoy {
    explicit Convoy(NetFilterKind filter) noexcept
        : carrier(Add(0.0, filter)), rider(Add(10.0, filter)), guest(Add(20.0, filter)) {
        auto added = Server().AddGroup("Red");
        REQUIRE(added);
        group = added.Value();
        AttachActor(bed.world, rider, RootOf(bed.world, carrier));
        AttachActor(bed.world, guest, ArmOf(bed.world, rider));
        bed.Pass(3);
        REQUIRE(AreAttached(true, true));
    }

    ObjectHandle Add(double x, NetFilterKind filter) noexcept {
        const ObjectHandle actor = bed.Spawn(x, false);
        bed.SetRange(actor, static_cast<float>(Range));
        CHECK(bed.server.SetFilter(actor, filter));
        CHECK(bed.server.SetReplicated(actor, true));
        return actor;
    }

    NetServerReplication& Server() noexcept {
        return bed.server.Server();
    }

    NetObjectId Id(ObjectHandle actor) noexcept {
        return bed.server.Find(actor);
    }

    bool IsAttached(ObjectHandle actor) noexcept {
        return PlacementOf(bed.server, actor).mode == NetPlacementMode::Attached;
    }

    bool AreAttached(bool isRider, bool isGuest) noexcept {
        return IsAttached(rider) == isRider && IsAttached(guest) == isGuest;
    }

    // 셋 모두에 한다.
    template <class Change>
    void Everyone(Change&& change) noexcept {
        for (const ObjectHandle actor : {carrier, rider, guest}) {
            CHECK(change(Id(actor)));
        }
    }

    RangeBed bed;
    ObjectHandle carrier;
    ObjectHandle rider;
    ObjectHandle guest;
    NetGroupId group;
};

// carrier에 rider가 붙어 있고, carrier는 살아 있는 채로 복제를 잃을 수 있다.
struct LossBed {
    LossBed() noexcept
        : token(RegisterNativeClass<LateCarrier>(server.types)),
          mountToken(RegisterNativeClass<LateMount>(server.types)) {
        REQUIRE((token && mountToken && server.Open()));
        (void)server.Connect();
        carrier = server.Spawn(ObjectTypeIdOf<LateCarrier>(), true);
        rider = server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
        AttachActor(*server.world, rider, RootOf(*server.world, carrier));
    }

    ~LossBed() {
        server.typeSet.Hold(Move(token));
        server.typeSet.Hold(Move(mountToken));
    }

    void Pass() noexcept {
        server.Frame();
        server.Send();
    }

    // 타입을 다시 읽을 메모리가 없다. 다음 패스가 carrier의 등록을 푼다.
    void Lose() noexcept {
        Lose(carrier, token);
    }

    // object는 registered로 등록한 타입의 것이다. registered는 새 revision의 것이 된다.
    void Lose(ObjectHandle object, Result<TypeRegistrationToken>& registered) noexcept {
        World& world = *server.world;
        auto current = world.Objects().AcquireType(world.Access(), object);
        REQUIRE(current);
        const TypeId type = current.Value().Id();
        registered = server.types.RegisterRevision(registered.Value(), current.Value().Schema(),
                                                   current.Value().Ops());
        REQUIRE(registered);
        auto next = server.types.Acquire(type);
        REQUIRE(next);
        server.failing.FailFromAttempt(1);
        REQUIRE(world.Objects().ReplaceRevision(world.Access(), object, next.Value()));
        server.failing.DisableFailure();
    }

    ServerWorld server{{}, false};
    GameLogCounter logs{server.allocator};
    decltype(RegisterNativeClass<LateCarrier>(server.types)) token;
    decltype(RegisterNativeClass<LateMount>(server.types)) mountToken;
    ObjectHandle carrier;
    ObjectHandle rider;
};

} // namespace

// 받는 연결을 정하는 공개 함수는 모두 그렇다. Actor를 빌린 채로 불러도 같다.
TEST(NetAudienceFollow_DirectChangesReachWhatIsAttached) {
    for (const bool isBorrowed : {false, true}) {
        const auto change = [isBorrowed](Convoy& convoy, ObjectHandle actor, auto&& call) noexcept {
            const NetObjectId id = convoy.Id(actor);
            if (isBorrowed) {
                CHECK(
                    convoy.bed.world.With<Actor>(actor, [&](Actor&) noexcept { CHECK(call(id)); }));
            } else {
                CHECK(call(id));
            }

            convoy.bed.Pass();
        };

        {
            // 필터다. rider가 carrier와 함께 보이지 않게 되면 rider가 묶음의 뿌리가 된다.
            Convoy convoy(NetFilterKind::Spatial);
            NetServerReplication& server = convoy.Server();
            CHECK(convoy.bed.IsWith(convoy.guest, convoy.carrier));
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.SetFilter(id, NetObjectFilter::OwnerOnly, false).IsOk();
            });
            CHECK(convoy.AreAttached(false, true));
            CHECK((convoy.bed.IsWith(convoy.rider, convoy.rider) &&
                   convoy.bed.IsWith(convoy.guest, convoy.rider)));
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.SetFilter(id, NetObjectFilter::Spatial, false).IsOk();
            });
            CHECK(convoy.AreAttached(true, true));
            CHECK((convoy.bed.IsWith(convoy.rider, convoy.carrier) &&
                   convoy.bed.IsWith(convoy.guest, convoy.carrier)));

            // 그룹이다. 묶음은 그대로다.
            change(convoy, convoy.rider, [&](NetObjectId id) noexcept {
                return server.SetObjectGroup(id, convoy.group).IsOk();
            });
            CHECK(convoy.AreAttached(true, false));
            CHECK(convoy.bed.IsWith(convoy.guest, convoy.carrier));
            change(convoy, convoy.rider, [&](NetObjectId id) noexcept {
                return server.SetObjectGroup(id, NetGroupId{}).IsOk();
            });
            CHECK(convoy.AreAttached(true, true));

            // 한꺼번에 바꾸는 것이다.
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server
                    .SetAudience(id, {.filter = NetObjectFilter::Spatial, .group = convoy.group})
                    .IsOk();
            });
            CHECK(convoy.AreAttached(false, true));
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.CopyAudience(id, convoy.Id(convoy.rider)).IsOk();
            });
            CHECK(convoy.AreAttached(true, true));
        }

        {
            // 소유 연결이다. 연결이 떠난 것도 같다.
            Convoy convoy(NetFilterKind::OwnerOnly);
            NetServerReplication& server = convoy.Server();
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.SetOwner(id, convoy.bed.there).IsOk();
            });
            CHECK(convoy.AreAttached(false, true));
            convoy.bed.server.replication->RemoveConnection(convoy.bed.there);
            convoy.bed.Pass();
            CHECK(
                (server.OwnerOf(convoy.Id(convoy.carrier)) == 0 && convoy.AreAttached(true, true)));
        }

        {
            // 필터가 보는 값이다. 다르면 판정을 빌리지 않는다.
            Convoy convoy(NetFilterKind::Custom);
            NetServerReplication& server = convoy.Server();
            const auto isJudgedBy = [&](ObjectHandle actor, ObjectHandle judge) noexcept {
                return server.JudgeOf(convoy.Id(actor)) == convoy.Id(judge);
            };
            CHECK((isJudgedBy(convoy.rider, convoy.carrier) &&
                   isJudgedBy(convoy.guest, convoy.carrier)));
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.SetObjectFilterData(id, 1).IsOk();
            });
            CHECK(convoy.AreAttached(false, true));
            CHECK(
                (isJudgedBy(convoy.rider, convoy.rider) && isJudgedBy(convoy.guest, convoy.rider)));
            change(convoy, convoy.carrier, [&](NetObjectId id) noexcept {
                return server.SetObjectFilterData(id, 0).IsOk();
            });
            CHECK(convoy.AreAttached(true, true));
            CHECK((isJudgedBy(convoy.rider, convoy.carrier) &&
                   isJudgedBy(convoy.guest, convoy.carrier)));
            // 빌리던 쪽의 값을 바꿔도 곧 스스로 정한다. 앞에서는 다음에 움직일 때까지 소유자에게만
            // 갔다.
            change(convoy, convoy.rider, [&](NetObjectId id) noexcept {
                return server.SetObjectFilterData(id, 2).IsOk();
            });
            CHECK(convoy.AreAttached(false, false));
            CHECK(
                (isJudgedBy(convoy.rider, convoy.rider) && isJudgedBy(convoy.guest, convoy.guest)));
        }
    }
}

// 네트워킹의 메모리가 없는 패스에 바꾼 것도 메모리가 돌아오면 따라간다.
TEST(NetAudienceFollow_ChangesSurviveMemoryFailure) {
    // 모자란 것이 없었던 시도까지 한다.
    bool wasShort = true;
    uint32 attempt = 0;
    while (wasShort) {
        ++attempt;
        Convoy convoy(NetFilterKind::Spatial);
        CHECK(convoy.Server().SetFilter(convoy.Id(convoy.carrier), NetObjectFilter::OwnerOnly,
                                        false));
        convoy.bed.server.failing.FailFromAttempt(attempt);
        convoy.bed.server.objects.FailFromAttempt(attempt);
        convoy.bed.server.Send();
        wasShort = convoy.bed.server.failing.Attempts() >= attempt ||
                   convoy.bed.server.objects.Attempts() >= attempt;
        convoy.bed.server.failing.DisableFailure();
        convoy.bed.server.objects.DisableFailure();
        convoy.bed.Pass();
        CHECK((convoy.AreAttached(false, true) && convoy.bed.IsWith(convoy.guest, convoy.rider)));
    }

    CHECK(attempt > 2);
}

// 편집 화면처럼 필드로 쓴 절대 플래그의 효과는 다음 Tick에 낸다. 그 앞에 보내도 붙은 것은 새 값에
// 맞는 묶음에 든다.
TEST(NetAudienceFollow_EditedFlagsRegroupAtOnce) {
    Convoy convoy(NetFilterKind::Spatial);
    World& world = convoy.bed.world;
    const ObjectHandle arm = ArmOf(world, convoy.rider);
    for (const bool isAbsolute : {true, false}) {
        auto type = world.Objects().AcquireType(world.Access(), arm);
        PropertyPathBuffer path;
        REQUIRE((type && ParsePropertyPath(type.Value(), "absoluteLocation", path)));
        FieldValue value(convoy.bed.server.allocator);
        value.kind = ValueKind::Bool;
        value.boolean = isAbsolute;
        REQUIRE(PathWrite(world.Objects(), world.Access(), arm, path.View(), value));
        MoveActor(world, convoy.guest, Vec3d(isAbsolute ? 1.0 : 2.0, 0.0, 0.0));
        convoy.bed.server.Send();
        CHECK(convoy.bed.IsWith(convoy.guest, isAbsolute ? convoy.guest : convoy.carrier));
        convoy.bed.Pass();
        CHECK(convoy.bed.IsWith(convoy.guest, isAbsolute ? convoy.guest : convoy.carrier));
    }
}

// 살아 있는 부모의 복제가 저절로 끝났다. 타입을 다시 읽을 메모리가 없었다. 붙은 것은 없는 부모를
// 가리키지 않는다.
TEST(NetAudienceFollow_LostParentsLetGo) {
    LossBed bed;
    ServerWorld& server = bed.server;
    World& world = *server.world;
    const ObjectHandle guest = server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
    bed.Pass();
    AttachActor(world, guest, RootOf(world, bed.rider));
    bed.Pass();
    REQUIRE((server.Has(bed.carrier) && server.Has(bed.rider)));
    REQUIRE(PlacementOf(server, bed.rider).mode == NetPlacementMode::Attached);
    const NetObjectId before = server.Find(bed.carrier);
    bed.Lose();
    for (uint32 count = 0; count < 3; ++count) {
        bed.Pass();
    }

    CHECK(server.Server().LostRegistrations() != 0);
    CHECK(!server.Server().IsRegistered(before));
    CHECK(world.HasActor(bed.carrier));
    // 다시 등록했으면 새 번호에 붙고, 아니면 월드 자리로 나간다.
    CHECK((PlacementOf(server, bed.rider).mode == NetPlacementMode::Attached) ==
          server.Has(bed.carrier));
    CHECK(PlacementOf(server, guest).mode == NetPlacementMode::Attached);
    CHECK(IsNear(LocationOf(world, bed.rider), LocationOf(world, bed.carrier), LocalTolerance));
}

// Actor는 그대로인데 붙은 component만 복제를 잃었다. 붙은 것은 없는 부분을 가리키지 않는다.
TEST(NetAudienceFollow_LostPartsLetGo) {
    LossBed bed;
    ServerWorld& server = bed.server;
    World& world = *server.world;
    auto added = world.AddComponent(bed.carrier, ObjectTypeIdOf<LateMount>());
    REQUIRE(added);
    const ObjectHandle mount = added.Value();
    AttachComponent(world, mount, RootOf(world, bed.carrier));
    AttachActor(world, bed.rider, mount);
    bed.Pass();
    bed.Pass();
    const auto isPart = [&]() noexcept {
        for (const NetObjectPart& part : server.Server().Parts(server.Find(bed.carrier))) {
            if (part.object == mount) {
                return true;
            }
        }

        return false;
    };
    const auto isNamed = [&]() noexcept {
        const NetPlacement placement = PlacementOf(server, bed.rider);
        return placement.target == NetPlacementTarget::Part && placement.part.Handle() == mount;
    };
    REQUIRE((isPart() && isNamed()));
    bed.Lose(mount, bed.mountToken);
    server.Send();
    REQUIRE((server.Server().LostRegistrations() != 0 && server.Has(bed.carrier)));
    for (uint32 count = 0; count < 3; ++count) {
        bed.Pass();
        CHECK(isPart() == isNamed());
    }

    CHECK(IsNear(LocationOf(world, bed.rider), PlacementOf(server, bed.rider).location,
                 LocalTolerance));
}

// 다음 패스를 기다리지 않고 받는 연결을 맞추는 함수도 같다. Custom은 묶음이 없어 다른 데서 드러나지
// 않는다.
TEST(NetAudienceFollow_LostJudgesLetGoAtOnce) {
    for (const bool stops : {false, true}) {
        LossBed bed;
        ServerWorld& server = bed.server;
        World& world = *server.world;
        const ObjectHandle other = server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
        auto group = server.Server().AddGroup("Red");
        REQUIRE(group);
        for (const ObjectHandle actor : {bed.carrier, bed.rider}) {
            REQUIRE(server.SetFilter(actor, NetFilterKind::Custom));
        }

        bed.Pass();
        bed.Pass();
        const NetObjectId judge = server.Find(bed.carrier);
        const NetObjectId rider = server.Find(bed.rider);
        REQUIRE((!judge.IsNull() && server.Server().JudgeOf(rider) == judge));
        bed.Lose();
        server.Send();
        REQUIRE((server.Server().LostRegistrations() != 0 && !server.Server().IsRegistered(judge)));
        REQUIRE(server.Server().JudgeOf(rider) == judge);
        MoveActor(world, bed.rider, Vec3d(3.0, 0.0, 0.0));
        if (stops) {
            CHECK(server.Stop(other, true));
        } else {
            CHECK(server.replication->RemoveGroup(group.Value()));
        }

        CHECK(server.Server().JudgeOf(rider) == rider);
        bed.Pass();
    }
}

} // namespace rocks::net::test::net_audience_follow_tests_file
