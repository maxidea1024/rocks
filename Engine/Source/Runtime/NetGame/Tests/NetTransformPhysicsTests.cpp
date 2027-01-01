#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 물리로 움직이는 Actor를 서버에서 클라이언트까지 보내는 시험이다(Docs/Design/GameNetworking
// 6.33·6.36절). body의 규칙 하나하나는 Physics의 PhysicsServerMovedTests가 본다.
namespace rocks::net::test::net_transform_physics_tests_file {

using world_fixture::PlacedCrate;

namespace {

constexpr double Height = 500.0;
constexpr double Apart = 100.0;

Span<const WorldSubsystemType> PhysicsTypes() noexcept {
    static const WorldSubsystemType types[] = {PhysicsWorldSubsystem::Type()};
    return Span<const WorldSubsystemType>(types);
}

struct Crate {
    bool simulates = false;
    // 게임이 켜 둔 설정값이다.
    bool wants = false;
    ObjectHandle weldRoot{};
    PhysicsBodyHandle body{};
};

Crate Read(World& world, ObjectHandle actor) noexcept {
    auto crate =
        world.With<PrimitiveComponent>(RootOf(world, actor), [](PrimitiveComponent& box) noexcept {
            return Crate{.simulates = box.IsSimulatingPhysics(),
                         .wants = box.GetBodySettings().simulatePhysics,
                         .weldRoot = box.WeldRoot(),
                         .body = box.PhysicsBody()};
        });
    CHECK(crate);
    return crate ? crate.Value() : Crate{};
}

Vec3d BodyVelocity(World& world, ObjectHandle actor) noexcept {
    auto read = world.GetPhysicsScene()->ReadKinematics(Read(world, actor).body);
    CHECK(read);
    return read ? read.Value().linearVelocity : Vec3d();
}

Vec3d ActorVelocity(World& world, ObjectHandle actor) noexcept {
    auto velocity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.Velocity(); });
    CHECK(velocity);
    return velocity ? velocity.Value() : Vec3d();
}

template <class Change>
void ChangeBox(World& world, ObjectHandle actor, Change&& change) noexcept {
    CHECK(world.With<BoxComponent>(RootOf(world, actor), [&](BoxComponent& box) noexcept {
        change(box);
        return Result<void>::Success();
    }));
}

// place에 두고 끝낸다. 끝내기 전에 change를 부른다.
template <class Change>
void Finish(World& world, ObjectHandle actor, const Vec3d& place, Change&& change) noexcept {
    ChangeBox(world, actor, change);
    CHECK(world.SetSpawnTransform(actor, Transform(Quatd::Identity(), place, Vec3d::One())));
    CHECK(world.FinishSpawning(actor));
}

struct PhysicsLink : PlacementLink {
    PhysicsLink() noexcept : PlacementLink(true, PhysicsTypes()) {
    }

    // 서버의 상자다. 클라이언트는 언제나 시뮬레이션을 켠 채 만든다.
    ObjectHandle AddCrate(const Vec3d& place, bool simulates = true) noexcept {
        const ObjectHandle crate = server.SpawnDeferred(ObjectTypeIdOf<PlacedCrate>(), true);
        Finish(Server(), crate, place,
               [simulates](BoxComponent& box) noexcept { box.SetSimulatePhysics(simulates); });
        return crate;
    }
};

// 두 상자를 place에서 붙인다. rider의 상대 자리는 (Apart, 0, 0)이다.
void Attach(World& world, ObjectHandle rider, ObjectHandle carrier, bool weld) noexcept {
    MoveActor(world, rider, Vec3d(Apart, 0.0, 0.0));
    const ObjectHandle parent = RootOf(world, carrier);
    AttachmentRules rules = AttachmentRules::KeepRelativeTransform();
    rules.weldSimulatedBodies = weld;
    CHECK(world.With<SceneComponent>(RootOf(world, rider), [&](SceneComponent& root) noexcept {
        return root.AttachTo(parent, rules);
    }));
}

// 떨어지지 않는 상자 셋을 나란히 놓는다. 시뮬레이션하는 것은 시작한 뒤에 붙여야 한다.
void SpawnRow(PhysicsLink& link, ObjectHandle (&crates)[3]) noexcept {
    double y = 0.0;
    for (ObjectHandle& crate : crates) {
        crate = link.AddCrate(Vec3d(0.0, y, Height));
        ChangeBox(link.Server(), crate,
                  [](BoxComponent& box) noexcept { box.SetEnableGravity(false); });
        y += 3.0 * Apart;
    }

    link.Settle();
}

void ForgetMoves(PhysicsLink& link) noexcept {
    Array<MovedActor> moved(link.server.allocator);
    CHECK(link.Server().TakeMovedActors(moved));
}

// actor가 다시 붙은 것으로 적혀 있는지다. 적힌 것은 그대로 둔다.
bool IsRelinked(PhysicsLink& link, ObjectHandle actor) noexcept {
    World& world = link.Server();
    Array<MovedActor> moved(link.server.allocator);
    CHECK(world.TakeMovedActors(moved));
    bool isRelinked = false;
    for (const MovedActor& entry : moved) {
        isRelinked = isRelinked || (entry.actor == actor && entry.isRelinked);
        world.MarkActorMoved(entry);
    }

    return isRelinked;
}

// 이쪽의 상자들도 서버와 같은 것에 합쳐져 있는지다.
bool HasSameWelds(PhysicsLink& link, const ObjectHandle (&crates)[3]) noexcept {
    bool isSame = true;
    for (const ObjectHandle crate : crates) {
        const ObjectHandle here = Read(link.Client(), link.Remote(crate)).weldRoot;
        const ObjectHandle there = Read(link.Server(), crate).weldRoot;
        const ObjectHandle expected =
            there.IsNull()
                ? ObjectHandle{}
                : RootOf(link.Client(), link.Remote(link.Server().GetOwningActor(there)));
        isSame = isSame && here == expected;
    }

    return isSame;
}

// 이쪽만의 겹침 상자를 놓고, 거기에 들어온 것을 센다. 동시에 하나만 있어야 한다.
class OverlapWatch {
public:
    static constexpr uint32 MaxTriggers = 4;

    explicit OverlapWatch(World& world) noexcept : world_(world) {
        PlacedCrate::SetOverlapHook(&OverlapWatch::Note, this);
    }

    ~OverlapWatch() {
        PlacedCrate::SetOverlapHook(nullptr, nullptr);
    }

    OverlapWatch(const OverlapWatch&) = delete;
    OverlapWatch& operator=(const OverlapWatch&) = delete;

    void Add(const Vec3d& place) noexcept {
        auto trigger = world_.SpawnActorDeferred<PlacedCrate>();
        REQUIRE((trigger && triggerCount_ < MaxTriggers));
        triggers_[triggerCount_++] = trigger.Value();
        Finish(world_, trigger.Value(), place, [](BoxComponent& box) noexcept {
            box.SetSimulatePhysics(false);
            CHECK(box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap));
        });
    }

    // Add한 차례의 상자에 들어온 횟수다.
    uint32 Count(uint32 trigger) const noexcept {
        return counts_[trigger];
    }

private:
    static void Note(PlacedCrate& crate, ObjectHandle, void* user) noexcept {
        OverlapWatch& self = *static_cast<OverlapWatch*>(user);
        if (&crate.GetWorld() != &self.world_) {
            return;
        }

        for (uint32 index = 0; index < self.triggerCount_; ++index) {
            self.counts_[index] += self.triggers_[index] == crate.Handle() ? 1 : 0;
        }
    }

    World& world_;
    ObjectHandle triggers_[MaxTriggers]{};
    uint32 counts_[MaxTriggers]{};
    uint32 triggerCount_ = 0;
};

} // namespace

// 떨어지는 상자는 서버를 그대로 따라온다. 갱신이 없으면 이쪽에서 더 떨어지지 않는다.
TEST(NetTransform_FallingCratesFollowTheServer) {
    PhysicsLink link;
    World& client = link.Client();
    const ObjectHandle crate = link.AddCrate(Vec3d(0.0, 0.0, Height));
    for (uint32 step = 0; step < 30; ++step) {
        REQUIRE(link.Step());
        CHECK(link.Matches(crate));
    }

    const ObjectHandle mine = link.Remote(crate);
    CHECK((Read(link.Server(), crate).simulates && LocationOf(client, mine).z < Height - 50.0));
    const Crate state = Read(client, mine);
    CHECK((!state.simulates && state.wants));
    CHECK(ActorVelocity(client, mine).z < -200.0);
    const Vec3d before = LocationOf(client, mine);
    for (uint32 frame = 0; frame < 30; ++frame) {
        link.client.Frame();
    }

    CHECK(IsNear(LocationOf(client, mine), before, 0.01));
    REQUIRE(link.Step());
    CHECK(link.Matches(crate));
}

// 바닥에 멈춘 상자는 속도 0까지 보내고 더 보내지 않는다. 다시 밀면 다시 따라온다.
TEST(NetTransform_RestingCratesGoQuiet) {
    PhysicsLink link;
    World& server = link.Server();
    const ObjectHandle floor = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedCrate>(), false);
    Finish(server, floor, Vec3d(0.0, 0.0, -20.0), [](BoxComponent& box) noexcept {
        CHECK(box.SetBoxExtent(Vec3d(2'000.0, 2'000.0, 20.0)));
        box.SetSimulatePhysics(false);
    });
    const ObjectHandle crate = link.AddCrate(Vec3d(0.0, 0.0, 60.0));
    const auto rest = [&]() noexcept {
        for (uint32 step = 0; step < 300; ++step) {
            REQUIRE(link.Step());
        }

        CHECK((link.Matches(crate) && ActorVelocity(server, crate) == Vec3d()));
        CHECK(ActorVelocity(link.Client(), link.Remote(crate)) == Vec3d());
        HeldPacket quiet;
        link.Hold(quiet);
        CHECK(quiet.writer.Items().IsEmpty());
        (void)link.Resolve(quiet, true);
    };
    rest();
    const double before = LocationOf(server, crate).x;
    ChangeBox(server, crate, [](BoxComponent& box) noexcept {
        box.SetPhysicsLinearVelocity(Vec3d(300.0, 0.0, 0.0));
    });
    REQUIRE((link.Step() && link.Step()));
    CHECK((link.Matches(crate) && ActorVelocity(link.Client(), link.Remote(crate)).x > 50.0));
    rest();
    CHECK(LocationOf(server, crate).x > before + 5.0);
}

// 늦게 들어온 연결의 상자는 처음부터 받은 자리에 있다. 원점의 것과 겹치지 않고, 떨어지지 않는다.
TEST(NetTransform_LateCratesStartInPlace) {
    PhysicsLink link;
    World& server = link.Server();
    const ObjectHandle crate = link.AddCrate(Vec3d(0.0, 0.0, Height));
    link.Settle(10);
    OtherClient late(link.server, PhysicsTypes());
    World& client = *late.client.world;
    REQUIRE(link.Step());
    const Vec3d place = LocationOf(server, crate);
    OverlapWatch watch(client);
    watch.Add(Vec3d());
    watch.Add(place);
    late.client.Frame();
    late.Receive();
    const ObjectHandle mine = late.client.Find(link.server.Find(crate));
    REQUIRE(late.client.IsLive(mine));
    for (uint32 frame = 0; frame < 20; ++frame) {
        late.client.Frame();
    }

    CHECK((watch.Count(0) == 0 && watch.Count(1) == 1));
    CHECK((client.IsActorMovedByServer(mine) && !Read(client, mine).simulates));
    CHECK(IsNear(LocationOf(client, mine), place, LocalTolerance));
}

// 새 부모 밑으로 갈 때 옛 값과 새 값을 섞은 자리를 지나지 않는다.
TEST(NetTransform_AttachingSkipsMixedPlaces) {
    PhysicsLink link;
    World& client = link.Client();
    const Vec3d far(0.0, 600.0, 900.0);
    const Vec3d start(300.0, 0.0, 900.0);
    const ObjectHandle carrier = link.AddCrate(far, false);
    const ObjectHandle rider = link.AddCrate(start, false);
    link.Settle();
    OverlapWatch watch(client);
    watch.Add(Vec3d(Apart, 0.0, 0.0)); // 새 상대 값을 월드 값으로 읽은 자리
    watch.Add(far + start);            // 옛 월드 값을 상대 값으로 읽은 자리
    watch.Add(far + Vec3d(Apart, 0.0, 0.0));
    link.client.Frame();
    Attach(link.Server(), rider, carrier, false);
    link.Settle();
    CHECK(link.Matches(rider));
    CHECK((watch.Count(0) == 0 && watch.Count(1) == 0 && watch.Count(2) == 1));
    // 이쪽 설정으로는 시뮬레이션하지만 붙은 채다.
    CHECK(Read(client, link.Remote(rider)).wants);
}

// 다른 Actor에 용접한 것은 이쪽에서도 합쳐져 함께 움직인다. 늦게 들어온 연결도 같고, 풀면 갈라진다.
TEST(NetTransform_WeldedCratesStayWelded) {
    PhysicsLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle carrier = link.AddCrate(Vec3d(0.0, 0.0, Height));
    const ObjectHandle rider = link.AddCrate(Vec3d(0.0, Apart, Height));
    for (const ObjectHandle crate : {carrier, rider}) {
        ChangeBox(server, crate, [](BoxComponent& box) noexcept { box.SetEnableGravity(false); });
    }

    // 시뮬레이션하는 것은 시작하며 부모에서 떨어진다. 시작한 뒤에 붙인다.
    link.Settle();
    Attach(server, rider, carrier, true);
    REQUIRE(Read(server, rider).weldRoot == RootOf(server, carrier));
    link.Settle();
    const ObjectHandle mine = link.Remote(rider);
    const ObjectHandle remoteCarrier = link.Remote(carrier);
    CHECK(Read(client, mine).weldRoot == RootOf(client, remoteCarrier));
    CHECK((link.Matches(carrier) && link.Matches(rider)));

    // 멈춰 있다 움직이기 시작하면 rider의 값은 바뀌지 않는다. 속도는 부모의 것으로 안다.
    ChangeBox(server, carrier, [](BoxComponent& box) noexcept {
        box.SetPhysicsLinearVelocity(Vec3d(240.0, 0.0, 0.0));
    });
    for (uint32 step = 0; step < 10; ++step) {
        REQUIRE(link.Step());
        CHECK((link.Matches(carrier) && link.Matches(rider)));
    }

    CHECK(ActorVelocity(server, rider).x > 200.0);
    CHECK(IsNear(ActorVelocity(client, mine), ActorVelocity(server, rider), 0.6));

    // 합친 것의 속도는 부모의 것이다. 자리만 쓰는 길로 가도 보내지 않는다.
    const NetPlacementWriter& placements = link.server.replication->Placements();
    const uint64 before = placements.WrittenAtOnce();
    server.MarkActorMoved(MovedActor{.actor = rider, .ownMoved = true});
    REQUIRE(link.Step());
    CHECK(placements.WrittenAtOnce() > before);
    CHECK(placements.MovingCount() == 1); // 부모만 다시 읽는다
    CHECK(server.With<NetTransform>(
        placements.TransformOf(link.server.Find(rider)),
        [](NetTransform& value) noexcept { CHECK(value.Velocity() == Vec3d()); }));

    OtherClient late(link.server, PhysicsTypes());
    REQUIRE(link.Step());
    late.Receive();
    World& second = *late.client.world;
    const ObjectHandle other = late.client.Find(link.server.Find(rider));
    const ObjectHandle otherCarrier = late.client.Find(link.server.Find(carrier));
    REQUIRE((late.client.IsLive(other) && late.client.IsLive(otherCarrier)));
    late.client.Frame();
    CHECK(Read(second, other).weldRoot == RootOf(second, otherCarrier));

    DetachActor(server, rider);
    REQUIRE(Read(server, rider).weldRoot.IsNull());
    link.Settle();
    CHECK(Read(client, mine).weldRoot.IsNull());
    CHECK((link.Matches(carrier) && link.Matches(rider)));
    late.Receive();
    CHECK(Read(second, other).weldRoot.IsNull());
}

// 이미 합친 것이 있는 상자를 다른 것에 합치다가 어디서 메모리가 모자라도, 이쪽의 용접은 서버의
// 것과 같다. 합치지 못한 아래의 것이 풀린 채로 남는 때가 있다.
TEST(NetTransform_FailedWeldsAreTold) {
    uint32 split = 0;
    bool isWhole = false;
    for (uint32 attempt = 1; attempt < 200 && !isWhole; ++attempt) {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        for (uint32 index = 0; index < 3; ++index) {
            crates[index] = link.AddCrate(Vec3d(0.0, 3.0 * Apart * index, Height));
            ChangeBox(server, crates[index],
                      [](BoxComponent& box) noexcept { box.SetEnableGravity(false); });
        }

        link.Settle();
        Attach(server, crates[2], crates[1], true);
        link.Settle();
        REQUIRE(Read(server, crates[2]).weldRoot == RootOf(server, crates[1]));
        MoveActor(server, crates[1], Vec3d(0.0, Apart, Height));
        AttachmentRules rules = AttachmentRules::KeepWorldTransform();
        rules.weldSimulatedBodies = true;
        const ObjectHandle parent = RootOf(server, crates[0]);
        link.server.objects.FailFromAttempt(attempt);
        (void)server.With<SceneComponent>(
            RootOf(server, crates[1]),
            [&](SceneComponent& root) noexcept { return root.AttachTo(parent, rules); });
        isWhole = link.server.objects.Attempts() < attempt;
        link.server.objects.DisableFailure();
        const Crate middle = Read(server, crates[1]);
        const Crate last = Read(server, crates[2]);
        split += !middle.weldRoot.IsNull() && last.weldRoot.IsNull() ? 1 : 0;
        link.Settle(4);
        for (uint32 index = 1; index < 3; ++index) {
            const ObjectHandle here = Read(link.Client(), link.Remote(crates[index])).weldRoot;
            const ObjectHandle there = Read(server, crates[index]).weldRoot;
            CHECK(here.IsNull() == there.IsNull());
            CHECK((there.IsNull() ||
                   here == RootOf(link.Client(), link.Remote(server.GetOwningActor(there)))));
        }
    }

    // 그런 때가 정말 있었고, 끝까지 가 보았다.
    CHECK((isWhole && split != 0));
}

// 합친 것이 있는 상자를 떼다가 어디서 메모리가 모자라도, 떼어 낸 것 아래의 것이 앞의 body에 합쳐진
// 채로 남지 않는다. 이쪽의 용접도 서버의 것과 같다.
TEST(NetTransform_FailedUnweldsLeaveNothingBehind) {
    bool isWhole = false;
    for (uint32 attempt = 1; attempt < 200 && !isWhole; ++attempt) {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        for (uint32 index = 0; index < 3; ++index) {
            crates[index] = link.AddCrate(Vec3d(0.0, Apart * index, Height));
            ChangeBox(server, crates[index],
                      [](BoxComponent& box) noexcept { box.SetEnableGravity(false); });
        }

        link.Settle();
        const ObjectHandle first = RootOf(server, crates[0]);
        Attach(server, crates[1], crates[0], true);
        Attach(server, crates[2], crates[1], true);
        link.Settle();
        REQUIRE((Read(server, crates[1]).weldRoot == first &&
                 Read(server, crates[2]).weldRoot == first));
        link.server.objects.FailFromAttempt(attempt);
        (void)server.With<SceneComponent>(
            RootOf(server, crates[1]), [](SceneComponent& root) noexcept { return root.Detach(); });
        isWhole = link.server.objects.Attempts() < attempt;
        link.server.objects.DisableFailure();
        const ObjectHandle last = Read(server, crates[2]).weldRoot;
        CHECK(Read(server, crates[1]).weldRoot.IsNull());
        CHECK((last.IsNull() || last == RootOf(server, crates[1])));
        link.Settle(4);
        for (uint32 index = 1; index < 3; ++index) {
            const ObjectHandle here = Read(link.Client(), link.Remote(crates[index])).weldRoot;
            const ObjectHandle there = Read(server, crates[index]).weldRoot;
            CHECK(here.IsNull() == there.IsNull());
            CHECK((there.IsNull() ||
                   here == RootOf(link.Client(), link.Remote(server.GetOwningActor(there)))));
        }
    }

    CHECK(isWhole);
}

// 붙은 채로 용접만 바꾼 것도 다시 붙은 것으로 적힌다. 붙은 곳은 그대로라 다른 데서 드러나지 않는다.
TEST(NetTransform_WeldsAloneAreTold) {
    uint32 split = 0;
    bool isWhole = false;
    for (uint32 attempt = 1; attempt < 200 && !isWhole; ++attempt) {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        SpawnRow(link, crates);
        // [0] <- [1]은 붙기만 하고, [2]는 [1]의 body에 합쳐져 있다.
        Attach(server, crates[1], crates[0], false);
        Attach(server, crates[2], crates[1], true);
        link.Settle();
        const ObjectHandle first = RootOf(server, crates[0]);
        const ObjectHandle second = RootOf(server, crates[1]);
        REQUIRE((Read(server, crates[1]).weldRoot.IsNull() &&
                 Read(server, crates[2]).weldRoot == second));
        ForgetMoves(link);
        link.server.objects.FailFromAttempt(attempt);
        ChangeBox(server, crates[1], [&](BoxComponent& box) noexcept { box.WeldTo(first); });
        isWhole = link.server.objects.Attempts() < attempt;
        link.server.objects.DisableFailure();
        const ObjectHandle middle = Read(server, crates[1]).weldRoot;
        const ObjectHandle last = Read(server, crates[2]).weldRoot;
        CHECK(!middle.IsNull() == IsRelinked(link, crates[1]));
        CHECK((last != second) == IsRelinked(link, crates[2]));
        split += !middle.IsNull() && last.IsNull() ? 1 : 0;
        CHECK((!isWhole || (middle == first && last == first)));
        link.Settle(4);
        CHECK(HasSameWelds(link, crates));
        ForgetMoves(link);
        ChangeBox(server, crates[1], [](BoxComponent& box) noexcept { box.UnWeldFromParent(); });
        CHECK((Read(server, crates[1]).weldRoot.IsNull() &&
               Read(server, crates[2]).weldRoot != first));
        CHECK(!middle.IsNull() == IsRelinked(link, crates[1]));
        link.Settle(4);
        CHECK(HasSameWelds(link, crates));
    }

    CHECK((isWhole && split != 0));
}

// 복제하는 component가 움직이며 부모의 body에 합쳐지거나 풀려도 그 패스에 나간다.
TEST(NetTransform_WeldedPartsAreTold) {
    PhysicsLink link;
    World& server = link.Server();
    const ObjectHandle crate = link.AddCrate(Vec3d(0.0, 0.0, Height), false);
    const ObjectHandle root = RootOf(server, crate);
    auto added = server.AddComponent<BoxComponent>(crate);
    REQUIRE(added);
    const ObjectHandle part = added.Value();
    // 기본 상자는 겹침만 알리고, 그런 것은 합치지 않는다.
    CHECK(server.With<BoxComponent>(part, [](BoxComponent& box) noexcept {
        return box.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics);
    }));
    AttachComponent(server, part, root);
    FlagComponent(server, part);
    double x = Apart;
    MoveComponent(server, part, Vec3d(x, 0.0, 0.0));
    link.Settle();
    const NetComponentWriter& parts = link.server.replication->Components();
    const auto placement = [&]() noexcept {
        auto read = server.With<NetComponentState>(
            parts.StateOf(part),
            [](NetComponentState& state) noexcept { return state.Placement(); });
        CHECK(read);
        return read ? read.Value() : NetPlacement{};
    };
    const auto move = [&]() noexcept {
        x += 10.0;
        MoveComponent(server, part, Vec3d(x, 0.0, 0.0));
    };
    REQUIRE((placement().mode == NetPlacementMode::Attached && !placement().welded));
    for (const bool welds : {true, false}) {
        move();
        CHECK(server.With<BoxComponent>(part, [&](BoxComponent& box) noexcept {
            if (welds) {
                box.WeldTo(root, StringView(), true); // 상자는 물리로 움직이지 않는다
            } else {
                box.UnWeldFromParent();
            }

            CHECK(box.IsWelded() == welds);
        }));
        const uint64 before = parts.WrittenAtOnce();
        link.Settle(1);
        CHECK((placement().welded == welds && placement().location.x == x));
        CHECK(parts.WrittenAtOnce() == before);
        move();
        link.Settle(1);
        CHECK((placement().welded == welds && placement().location.x == x));
        // 합쳐진 것을 옮기면 부모의 body에 다시 합치므로 붙은 곳부터 다시 정한다.
        CHECK(parts.WrittenAtOnce() == before + (welds ? 0 : 1));
    }
}

// 앞의 body에 합쳐져 있던 것은, 사이의 것이 풀리거나 떨어지면 사이의 것이 스스로 움직이지 않아도
// 풀린다. 떨어진 것 안에서 합쳐진 것은 그대로다.
TEST(NetTransform_WeldsEndWhereTheLinkEnds) {
    // 사이의 것이 시뮬레이션하지 않으면 아래의 것을 자기 body에 다시 합치지 않는다.
    {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        SpawnRow(link, crates);
        ChangeBox(server, crates[1],
                  [](BoxComponent& box) noexcept { box.SetSimulatePhysics(false); });
        const ObjectHandle first = RootOf(server, crates[0]);
        Attach(server, crates[1], crates[0], true);
        Attach(server, crates[2], crates[1], true);
        REQUIRE((Read(server, crates[1]).weldRoot == first &&
                 Read(server, crates[2]).weldRoot == first));
        link.Settle();
        CHECK(HasSameWelds(link, crates));
        ChangeBox(server, crates[1], [](BoxComponent& box) noexcept { box.UnWeldFromParent(); });
        CHECK((Read(server, crates[1]).weldRoot.IsNull() &&
               Read(server, crates[2]).weldRoot.IsNull()));
        link.Settle();
        CHECK(HasSameWelds(link, crates));
    }

    // 사이의 것에 body가 없으면 아래의 것만 합쳐져 있다.
    {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        SpawnRow(link, crates);
        ChangeBox(server, crates[1], [](BoxComponent& box) noexcept {
            CHECK(box.SetCollisionEnabled(CollisionEnabled::NoCollision));
        });
        Attach(server, crates[1], crates[0], false);
        Attach(server, crates[2], crates[1], true);
        REQUIRE((Read(server, crates[1]).weldRoot.IsNull() &&
                 Read(server, crates[2]).weldRoot == RootOf(server, crates[0])));
        link.Settle();
        DetachActor(server, crates[1]);
        CHECK(Read(server, crates[2]).weldRoot.IsNull());
        link.Settle();
        CHECK(Read(link.Client(), link.Remote(crates[2])).weldRoot.IsNull());
    }

    // 떨어진 것의 body에 합쳐져 있던 것이다.
    {
        PhysicsLink link;
        World& server = link.Server();
        ObjectHandle crates[3];
        SpawnRow(link, crates);
        const ObjectHandle second = RootOf(server, crates[1]);
        Attach(server, crates[1], crates[0], false);
        Attach(server, crates[2], crates[1], true);
        REQUIRE(Read(server, crates[2]).weldRoot == second);
        link.Settle();
        CHECK(HasSameWelds(link, crates));
        DetachActor(server, crates[1]);
        CHECK(Read(server, crates[2]).weldRoot == second);
        link.Settle();
        CHECK(HasSameWelds(link, crates));
    }
}

// 놓은 상자는 받은 속도로 이쪽에서 이어 떨어진다. 용접된 것은 합쳐진 채로 함께 떨어진다.
TEST(NetTransform_ReleasedCratesKeepFalling) {
    for (const bool stops : {false, true}) {
        for (const bool welded : {false, true}) {
            PhysicsLink link;
            World& server = link.Server();
            World& client = link.Client();
            const ObjectHandle carrier = link.AddCrate(Vec3d(0.0, 0.0, Height));
            ObjectHandle rider;
            if (welded) {
                rider = link.AddCrate(Vec3d(0.0, Apart, Height));
                link.server.Frame();
                Attach(server, rider, carrier, true);
            }

            ChangeBox(server, carrier, [](BoxComponent& box) noexcept {
                box.SetPhysicsLinearVelocity(Vec3d(180.0, 0.0, 0.0));
            });
            for (uint32 step = 0; step < 10; ++step) {
                REQUIRE(link.Step());
            }

            const ObjectHandle mine = link.Remote(carrier);
            const ObjectHandle remoteRider = welded ? link.Remote(rider) : ObjectHandle{};
            const Vec3d place = LocationOf(server, carrier);
            const Vec3d velocity = ActorVelocity(server, carrier);
            const auto release = [&](ObjectHandle actor) noexcept {
                CHECK((stops ? link.server.Stop(actor, true) : link.SetFollows(actor, false)));
            };
            // 부모를 먼저 끝내면 rider는 월드 자리로 나가 풀린다.
            if (welded && stops) {
                release(rider);
            }

            release(carrier);

            REQUIRE((link.Exchange() && link.Exchange()));
            CHECK((!client.IsActorMovedByServer(mine) && Read(client, mine).simulates));
            CHECK(IsNear(LocationOf(client, mine), place, LocalTolerance));
            CHECK(IsNear(BodyVelocity(client, mine), velocity, 1.0));
            CHECK((!welded || Read(client, remoteRider).weldRoot == RootOf(client, mine)));
            for (uint32 frame = 0; frame < 20; ++frame) {
                link.client.Frame();
            }

            const Vec3d fallen = LocationOf(client, mine);
            CHECK((fallen.x > place.x + 30.0 && fallen.z < place.z - 30.0));
            CHECK((!welded || IsNear(LocationOf(client, remoteRider) - fallen,
                                     LocationOf(server, rider) - LocationOf(server, carrier),
                                     WorldTolerance)));
            if (!welded || stops) {
                continue;
            }

            // 놓은 뒤에 들어온 연결에서도 합쳐진 채로 시작해 함께 떨어진다.
            OtherClient late(link.server, PhysicsTypes());
            late.Receive();
            World& second = *late.client.world;
            const ObjectHandle first = late.client.Find(link.server.Find(carrier));
            const ObjectHandle other = late.client.Find(link.server.Find(rider));
            REQUIRE((late.client.IsLive(first) && late.client.IsLive(other)));
            const Vec3d start = LocationOf(second, first);
            const Vec3d apart = LocationOf(second, other) - start;
            for (uint32 frame = 0; frame < 20; ++frame) {
                late.client.Frame();
            }

            CHECK(Read(second, other).weldRoot == RootOf(second, first));
            CHECK(LocationOf(second, first).z < start.z - 30.0);
            CHECK(IsNear(LocationOf(second, other) - LocationOf(second, first), apart,
                         WorldTolerance));
        }
    }
}

// 딸린 상자는 붙은 동안의 용접까지 서버를 따르고, 떼면 이쪽의 물리로 움직인다.
TEST(NetPrefabCompanion_WeldsAndFallsHere) {
    constexpr Guid Crates{0x4e505245'46414211ull, 1};
    GameLogCounter logs(NetAllocator());
    PrefabLink link(true, {}, PhysicsTypes());
    ObjectHandle roots[] = {link.Author<PlacedCrate>(false), link.Author<PlacedCrate>(false)};
    link.Sort(roots);
    link.Flag(roots[0], true);
    MoveActor(link.Source(), roots[0], Vec3d(0.0, 0.0, Height));
    MoveActor(link.Source(), roots[1], Vec3d(0.0, 0.0, 3.0 * Height));
    link.Publish(Crates, roots);
    auto spawned = link.TrySpawn(Crates);
    REQUIRE((spawned && spawned.Value().actors.Size() == 2));
    const ObjectHandle carrier = spawned.Value().actors[0];
    const ObjectHandle rider = spawned.Value().actors[1];
    // 시뮬레이션하지 않는 부모에는 용접되지 않는다. 떠 있는 상자에 붙인다.
    for (const ObjectHandle crate : {carrier, rider}) {
        ChangeBox(link.Server(), crate,
                  [](BoxComponent& box) noexcept { box.SetEnableGravity(false); });
    }

    link.Settle();
    const ObjectHandle mine = link.Remote(rider);
    const ObjectHandle remoteCarrier = link.Remote(carrier);
    REQUIRE((link.client.IsLive(mine) && link.client.IsLive(remoteCarrier)));
    CHECK(link.server.Server().IsCompanion(link.server.Find(rider)));
    CHECK((Read(link.Client(), mine).simulates && link.client.HasAuthority(mine)));

    Attach(link.Server(), rider, carrier, true);
    link.Settle();
    REQUIRE(Read(link.Server(), rider).weldRoot == RootOf(link.Server(), carrier));
    CHECK(Read(link.Client(), mine).weldRoot == RootOf(link.Client(), remoteCarrier));
    MoveActor(link.Server(), carrier, Vec3d(70.0, 0.0, Height));
    link.Settle();
    CHECK(
        IsNear(LocationOf(link.Client(), mine), LocationOf(link.Server(), rider), WorldTolerance));

    DetachActor(link.Server(), rider);
    link.Settle();
    CHECK(Read(link.Client(), mine).weldRoot.IsNull());
    CHECK((Read(link.Server(), rider).simulates && Read(link.Client(), mine).simulates));
    const double before = LocationOf(link.Client(), mine).z;
    link.Settle(10);
    CHECK(LocationOf(link.Client(), mine).z < before - 1.0);
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_transform_physics_tests_file
