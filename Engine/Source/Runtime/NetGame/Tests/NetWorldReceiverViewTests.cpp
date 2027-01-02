#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 받은 자리를 보는 시각에 놓는 시험이다(Docs/Design/GameNetworking 9.25절). 서버는 Step마다 tick
// 하나를 보내고, 보는 시각은 손으로 정한다.
namespace rocks::net::test {
namespace net_world_receiver_view_tests_file {

namespace {

constexpr NetTrackSettings Settings{
    .stepSeconds = 0.01, .sendTicks = 1.0, .extrapolateSeconds = 0.1, .halfLifeMs = 50};
constexpr double Delay = 4.0;

struct ViewBed : PlacementLink {
    NetWorldReceiver& Receiver() noexcept {
        return *client.receiver;
    }

    // 서버가 tick 하나를 보내고 클라이언트가 delay만큼 뒤를 본다.
    void Next(double elapsed = 0.01) noexcept {
        const double view = static_cast<double>(server.tick) + 1.0 - delay;
        Receiver().SetView(ViewAt(view), Settings);
        CHECK(Step());
        Receiver().Interpolate(elapsed);
    }

    void Run(uint32 steps) noexcept {
        for (uint32 step = 0; step < steps; ++step) {
            Next();
        }
    }

    static NetViewTime ViewAt(double ticks) noexcept {
        return ticks >= 1.0 ? NetViewTime{.tick = NetTick(1)}.After(ticks - 1.0)
                            : NetViewTime{.tick = NetTick(1)};
    }

    double X(ObjectHandle actor) noexcept {
        return LocationOf(Client(), Remote(actor)).x;
    }

    void MoveTo(ObjectHandle actor, double x, double speed) noexcept {
        MoveActor(Server(), actor, {x, 0.0, 0.0});
        CHECK(Server().With<SceneComponent>(RootOf(Server(), actor),
                                            [speed](SceneComponent& scene) noexcept {
                                                scene.SetComponentVelocity({speed, 0.0, 0.0});
                                            }));
    }

    double delay = Delay;
};

bool IsNear(double value, double wanted, double slack = 0.11) noexcept {
    return math::Abs(value - wanted) <= slack;
}

} // namespace

// 클라이언트는 서버가 delay tick 앞에 있던 자리를 본다.
TEST(NetWorldReceiverView_ShowsWhereTheServerWas) {
    ViewBed bed;
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    double x = 0.0;
    for (uint32 step = 0; step < 20; ++step) {
        x += 1.0;
        bed.MoveTo(actor, x, 100.0);
        bed.Next();
        CHECK(IsNear(bed.X(actor), math::Max(x - Delay, 0.0)));
    }

    CHECK(bed.Receiver().TrackedCount() == 1);
    bed.MoveTo(actor, x, 0.0);
    bed.Run(8);
    CHECK(IsNear(bed.X(actor), x));
    CHECK(bed.Receiver().TrackedCount() == 0);
    CHECK(bed.Matches(actor));
}

// 보지 않으면 받은 대로 놓고, 도중에 끄면 밀린 것을 바로 놓는다.
TEST(NetWorldReceiverView_PlacesAtOnceWithoutAView) {
    ViewBed bed;
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    bed.MoveTo(actor, 10.0, 0.0);
    bed.Next();
    CHECK(IsNear(bed.X(actor), 0.0));
    bed.Receiver().SetView({}, {});
    CHECK(bed.Receiver().TrackedCount() == 0);
    CHECK(bed.Step());
    CHECK(IsNear(bed.X(actor), 10.0));
    bed.MoveTo(actor, 20.0, 0.0);
    CHECK(bed.Step());
    CHECK(IsNear(bed.X(actor), 20.0));
}

// 붙고 떼는 것은 그 tick을 볼 때 하고, 붙은 동안에는 부모를 따라 상대 자리를 잇는다.
TEST(NetWorldReceiverView_AttachesWhenThatTickIsShown) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle child = bed.Add();
    bed.Run(8);
    const auto parentOf = [&]() noexcept {
        return ParentOf(bed.Client(), RootOf(bed.Client(), bed.Remote(child)));
    };
    AttachActor(bed.Server(), child, RootOf(bed.Server(), parent));
    bed.Next();
    CHECK(parentOf().IsNull());
    bed.Run(static_cast<uint32>(Delay) - 1);
    CHECK(parentOf().IsNull());
    bed.Next();
    CHECK(parentOf() == RootOf(bed.Client(), bed.Remote(parent)));
    MoveActor(bed.Server(), child, {5.0, 0.0, 0.0});
    bed.Run(8);
    CHECK(bed.Matches(child));
    DetachActor(bed.Server(), child);
    bed.Run(2);
    CHECK(!parentOf().IsNull());
    bed.Run(6);
    CHECK(parentOf().IsNull());
    CHECK(bed.Matches(child));
    CHECK(bed.Receiver().TrackedCount() == 0);
}

// 계속 새 자리가 와도 붙는 일이 밀리지 않는다.
TEST(NetWorldReceiverView_AttachesWhileItKeepsMoving) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle child = bed.Add();
    bed.Run(8);
    AttachActor(bed.Server(), child, RootOf(bed.Server(), parent));
    for (uint32 step = 0; step < 12; ++step) {
        MoveActor(bed.Server(), child, {static_cast<double>(step), 0.0, 0.0});
        bed.Next();
    }

    CHECK(ParentOf(bed.Client(), RootOf(bed.Client(), bed.Remote(child))) ==
          RootOf(bed.Client(), bed.Remote(parent)));
    bed.Run(8);
    CHECK(bed.Matches(child));
}

// 잠깐 붙었다 떨어진 부모가 이미 없어졌어도 기다리지 않는다.
TEST(NetWorldReceiverView_SkipsALinkThatIsGone) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle child = bed.Add();
    bed.Run(8);
    AttachActor(bed.Server(), child, RootOf(bed.Server(), parent));
    bed.Next();
    DetachActor(bed.Server(), child);
    bed.Next();
    CHECK(bed.Server().DestroyActor(parent));
    MoveActor(bed.Server(), child, {7.0, 0.0, 0.0});
    bed.Run(10);
    CHECK(bed.Matches(child));
    CHECK(bed.Receiver().TrackedCount() == 0);
}

// 이쪽 게임이 떼어 놓아도 다시 붙는다.
TEST(NetWorldReceiverView_ReturnsWhatTheGameDetached) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle child = bed.Add();
    AttachActor(bed.Server(), child, RootOf(bed.Server(), parent));
    bed.Run(10);
    MoveActor(bed.Server(), child, {3.0, 0.0, 0.0});
    bed.Next();
    DetachActor(bed.Client(), bed.Remote(child));
    bed.Run(8);
    CHECK(bed.Matches(child));
}

// 조종을 시작하면 밀린 자리를 버리고, 끝나면 있던 자리에서 서버의 자리로 이어진다.
TEST(NetWorldReceiverView_HandsTheRootOverSmoothly) {
    ViewBed bed;
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    bed.MoveTo(actor, 10.0, 0.0);
    bed.Next();
    CHECK(bed.Receiver().TrackedCount() == 1);
    const ObjectHandle remote = bed.Remote(actor);
    const ObjectHandle mine[] = {remote};
    bed.Receiver().SetSelfMoved(mine);
    CHECK(bed.Receiver().TrackedCount() == 0);
    CHECK(IsNear(bed.X(actor), 10.0));
    MoveActor(bed.Client(), remote, {40.0, 0.0, 0.0});
    bed.MoveTo(actor, 30.0, 0.0);
    bed.Run(3);
    CHECK(IsNear(bed.X(actor), 40.0));
    bed.Receiver().SetSelfMoved({});
    bed.Next(0.0);
    CHECK(IsNear(bed.X(actor), 40.0));
    bed.Next(0.05);
    CHECK(IsNear(bed.X(actor), 35.0));
    bed.Next(5.0);
    CHECK(IsNear(bed.X(actor), 30.0));
    bed.Run(2);
    CHECK(bed.Receiver().TrackedCount() == 0);
    CHECK(bed.Matches(actor));
}

// 놓는 것은 밀린 자리를 모두 지나 마지막 자리에 남고, 없애는 것은 기다리지 않는다.
TEST(NetWorldReceiverView_FinishesWhatIsReleased) {
    ViewBed bed;
    const ObjectHandle kept = bed.Add();
    const ObjectHandle gone = bed.Add();
    bed.Run(8);
    const ObjectHandle here = bed.Remote(kept);
    const ObjectHandle there = bed.Remote(gone);
    bed.MoveTo(kept, 10.0, 0.0);
    bed.MoveTo(gone, 10.0, 0.0);
    bed.Next();
    CHECK(bed.Receiver().TrackedCount() == 2);
    CHECK(bed.Server().With<Actor>(
        kept, [](Actor& actor) noexcept { (void)actor.StopReplication(true); }));
    CHECK(bed.Server().DestroyActor(gone));
    bed.Run(2);
    CHECK(!bed.client.IsLive(there));
    CHECK(IsNear(LocationOf(bed.Client(), here).x, 10.0));
    CHECK(bed.Receiver().TrackedCount() == 0);
}

// 손실이 있어도 끝에는 서버와 같다.
TEST(NetWorldReceiverView_EndsWhereTheServerIs) {
    for (uint32 seed = 1; seed <= 20; ++seed) {
        ViewBed bed;
        ObjectHandle actors[4];
        for (ObjectHandle& actor : actors) {
            actor = bed.Add();
        }

        bed.Run(8);
        RandomStream random(static_cast<int32>(seed));
        bed.loss = &random;
        bed.lossPercent = 20;
        for (uint32 step = 0; step < 60; ++step) {
            const uint32 index = random.NextUInt32Below(4);
            const ObjectHandle actor = actors[index];
            switch (random.NextUInt32Below(5)) {
            case 0:
                DetachActor(bed.Server(), actor);
                break;
            case 1:
                if (index != 0) {
                    AttachActor(bed.Server(), actor,
                                RootOf(bed.Server(), actors[random.NextUInt32Below(index)]));
                }

                break;
            case 2:
                TeleportActor(bed.Server(), actor,
                              {static_cast<double>(random.NextUInt32Below(900)), 0.0, 0.0});
                break;
            default:
                MoveActor(bed.Server(), actor,
                          {static_cast<double>(random.NextUInt32Below(30)), 1.0, 0.0});
                break;
            }

            bed.Next();
        }

        bed.lossPercent = 0;
        bed.Run(30);
        for (const ObjectHandle actor : actors) {
            CHECK(bed.Matches(actor));
        }

        CHECK(bed.Receiver().TrackedCount() == 0);
    }
}

// 스텝이 없던 frame의 서버는 바뀐 값을 같은 tick으로 보낸다.
TEST(NetWorldReceiverView_KeepsTheLastOfOneTick) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    const auto again = [&]() noexcept {
        --bed.server.tick;
        bed.Next();
    };
    bed.MoveTo(actor, 10.0, 0.0);
    bed.Next();
    bed.MoveTo(actor, 20.0, 0.0);
    again();
    bed.Run(8);
    CHECK(bed.Matches(actor));
    CHECK(bed.Receiver().TrackedCount() == 0);

    bed.MoveTo(actor, 25.0, 0.0);
    bed.Next();
    AttachActor(bed.Server(), actor, RootOf(bed.Server(), parent));
    again();
    bed.Run(8);
    CHECK(bed.Matches(actor));
    CHECK(bed.Receiver().TrackedCount() == 0);

    // 이미 지난 tick이어도 같다.
    bed.delay = 0.0;
    bed.Run(4);
    MoveActor(bed.Server(), actor, {3.0, 0.0, 0.0});
    bed.Next();
    MoveActor(bed.Server(), actor, {6.0, 0.0, 0.0});
    again();
    bed.Run(60);
    CHECK(bed.Matches(actor));
    CHECK(bed.Receiver().TrackedCount() == 0);
}

// 이쪽이 옮기던 것을 서버가 붙이면 바로 붙는다. 조종을 시작한 자리로 돌아가지 않는다.
TEST(NetWorldReceiverView_AttachesWhatWeMoveAtOnce) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    const ObjectHandle remote = bed.Remote(actor);
    const ObjectHandle mine[] = {remote};
    bed.Receiver().SetSelfMoved(mine);
    MoveActor(bed.Client(), remote, {400.0, 0.0, 0.0});
    bed.MoveTo(actor, 400.0, 0.0);
    bed.Run(3);
    CHECK(IsNear(bed.X(actor), 400.0));
    AttachActor(bed.Server(), actor, RootOf(bed.Server(), parent));
    bed.Next();
    CHECK(ParentOf(bed.Client(), RootOf(bed.Client(), remote)) ==
          RootOf(bed.Client(), bed.Remote(parent)));
    CHECK(IsNear(bed.X(actor), 400.0));
    CHECK(bed.Receiver().TrackedCount() == 0);
    DetachActor(bed.Server(), actor);
    bed.Run(8);
    CHECK(ParentOf(bed.Client(), RootOf(bed.Client(), remote)).IsNull());
}

// 붙는 것이 밀려 있을 때 조종을 시작하면 바로 붙고, 떨어지면 이쪽이 옮긴다.
TEST(NetWorldReceiverView_TakesOverWhileAnAttachWaits) {
    ViewBed bed;
    const ObjectHandle parent = bed.Add();
    const ObjectHandle actor = bed.Add();
    bed.Run(8);
    const ObjectHandle remote = bed.Remote(actor);
    const auto parentOf = [&]() noexcept {
        return ParentOf(bed.Client(), RootOf(bed.Client(), remote));
    };
    AttachActor(bed.Server(), actor, RootOf(bed.Server(), parent));
    bed.Next();
    CHECK(parentOf().IsNull());
    const ObjectHandle mine[] = {remote};
    bed.Receiver().SetSelfMoved(mine);
    CHECK(bed.Receiver().TrackedCount() == 0);
    CHECK(!parentOf().IsNull());
    DetachActor(bed.Server(), actor);
    bed.Run(3);
    CHECK(parentOf().IsNull());
    MoveActor(bed.Client(), remote, {50.0, 0.0, 0.0});
    bed.Run(8);
    CHECK(IsNear(bed.X(actor), 50.0));
}

// NetAtViewTime 필드도 같은 시각을 따른다. 나머지 필드는 받은 대로 쓴다.
TEST(NetWorldReceiverView_WritesTimedFieldsWithTheirTick) {
    ViewBed bed;
    const ObjectHandle actor = bed.Add(ObjectTypeIdOf<world_fixture::ShownActor>());
    bed.Run(8);
    const auto shown = [&]() noexcept {
        struct Seen {
            int32 pose = 0;
            int32 calls = 0;
            int32 score = 0;
        } seen;
        CHECK(bed.Client().With<world_fixture::ShownActor>(
            bed.Remote(actor), [&](const world_fixture::ShownActor& value) noexcept {
                seen = {value.pose, value.poseCalls, value.score};
            }));
        return seen;
    };
    const auto pose = [&](int32 value) noexcept {
        CHECK(bed.Server().With<world_fixture::ShownActor>(
            actor, [&](world_fixture::ShownActor& target) noexcept {
                target.pose = value;
                target.score = value;
            }));
        MarkField(bed.Server(), actor, "pose");
        MarkField(bed.Server(), actor, "score");
    };
    const int32 calls = shown().calls;
    pose(5);
    bed.Next();
    CHECK((shown().pose == 0 && shown().score == 5 && shown().calls == calls));
    uint32 waited = 1;
    while (shown().pose == 0 && waited < 10) {
        bed.Next();
        ++waited;
    }

    // delay만큼 뒤를 본다.
    CHECK((shown().pose == 5 && shown().calls == calls + 1));
    CHECK((waited >= static_cast<uint32>(Delay) && waited <= static_cast<uint32>(Delay) + 1));

    // 보는 시각이 없어지면 바로 쓴다.
    pose(6);
    bed.Next();
    CHECK(shown().pose == 5);
    bed.Receiver().SetView({}, {});
    CHECK(bed.Step());
    CHECK((shown().pose == 6 && shown().calls == calls + 2));
}

} // namespace net_world_receiver_view_tests_file
} // namespace rocks::net::test
