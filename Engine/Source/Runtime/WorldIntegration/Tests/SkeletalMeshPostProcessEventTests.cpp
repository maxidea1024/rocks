#include "AnimationPostProcessRig.h"

#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 후처리 그래프의 이벤트다(Docs/Design/AnimationGraph 19.9절). withEvents인 후처리에는 0.25초의
// nudge와 0.5–0.75초의 hold가 있다.
namespace rocks::test {
namespace skeletal_mesh_post_process_event_tests_file {

using namespace graph_component_fixture;

// 시작부터 여기까지면 nudge를 지난다.
constexpr double PastNudge = 0.3125;
// hold가 진행 중인 시각이다.
constexpr double DuringHold = 0.625;

PostSpec Eventful() noexcept {
    PostSpec spec;
    spec.withEvents = true;
    return spec;
}

struct PostEventRig : PostRig {
    // hold를 한 번 시작한 후처리를 돌린다.
    bool PlayToHold() noexcept {
        return ready && UseGraph() && UsePost(Eventful()) && Tick(DuringHold) &&
               CountOf(Phase::Triggered, "nudge") == 1 && Holds(1, 0);
    }

    bool Holds(usize began, usize ended) noexcept {
        return CountOf(Phase::Began, "hold") == began && CountOf(Phase::Ended, "hold") == ended;
    }

    // name을 처음 받은 순서다. 없으면 Recorder::NotFound다.
    usize OrderOf(StringView name) noexcept {
        const Name expected = N(name);
        for (usize index = 0; index < recorder.seen.Size(); ++index) {
            if (recorder.seen[index].source == Seen::Source::Event &&
                recorder.seen[index].name == expected) {
                return index;
            }
        }

        return Recorder::NotFound;
    }
};

// 주 재생, 컴포지션, 후처리의 순서다.
TEST(SkeletalMeshPostEvent_Order) {
    PostEventRig rig;
    GraphSpec main;
    main.withEvents = true;
    const MutableComposition data = rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, FastestArm);
    REQUIRE(data);
    // 컴포지션이 주 재생을 다 가리면 주 재생은 갱신되지 않는다.
    data->blendIn.time = 1.0f;
    REQUIRE(rig.ready && rig.AddEvent(data, "combo", 0.25f, 0.0f, false) && rig.UseGraph(main) &&
            rig.UsePost(Eventful()) && rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() &&
            rig.Tick(PastNudge));
    CHECK(rig.OrderOf("step") != Recorder::NotFound && rig.OrderOf("nudge") != Recorder::NotFound);
    CHECK(rig.OrderOf("step") < rig.OrderOf("combo") &&
          rig.OrderOf("combo") < rig.OrderOf("nudge"));
}

// 후처리의 상태 알림은 주 재생의 이벤트 다음, 후처리의 이벤트 앞이다.
TEST(SkeletalMeshPostEvent_StateChanges) {
    PostEventRig rig;
    PostSpec post;
    post.hasStates = true;
    REQUIRE(rig.PlayStates() && rig.UsePost(post) && rig.Request("PostProcess/Go") &&
            rig.Tick(PastNudge));
    REQUIRE(!rig.changes.IsEmpty() && rig.changes.Last().machine == rig.N(PostMachine));
    CHECK(rig.eventsBefore == 1 && rig.OrderOf("step") == 0 && rig.OrderOf("turned") == 1);
}

// 후처리가 끝나는 까닭과 상관없이 진행 중인 구간은 한 번 끝난다.
TEST(SkeletalMeshPostEvent_EndsOnce) {
    enum class End : uint8 {
        Disabled,
        OtherGraph,
        NoGraph,
        NewData,
        SameAsMain,
        Leader,
        NoMesh,
        NewMesh,
        Destroy
    };
    for (const End end : {End::Disabled, End::OtherGraph, End::NoGraph, End::NewData,
                          End::SameAsMain, End::Leader, End::NoMesh, End::NewMesh, End::Destroy}) {
        PostEventRig rig;
        REQUIRE(rig.PlayToHold());
        bool done = false;
        switch (end) {
        case End::Disabled:
            done = rig.EnablePost(false);
            break;
        case End::OtherGraph:
            done = rig.SetPost(OtherPostAsset);
            break;
        case End::NoGraph:
            done = rig.SetPost(AssetId{});
            break;
        case End::NewData:
            done = rig.ApplyPost(rig.NewPost(Eventful()));
            break;
        case End::SameAsMain:
            done = rig.SetGraph(PostAsset);
            break;
        case End::Leader: {
            const ObjectHandle leader = rig.fixture.AddMesh();
            done = !leader.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(leader).IsOk();
            });
            break;
        }
        case End::NoMesh:
            done = rig.SetMesh({});
            break;
        case End::NewMesh:
            done = rig.ApplyMesh(HeroAsset);
            break;
        case End::Destroy:
            // 끝은 파괴를 처리하는 월드 갱신에서 난다.
            done = rig.fixture.world->DestroyComponent(rig.component).IsOk() &&
                   rig.fixture.world->Tick(0.0).IsOk();
            break;
        }

        REQUIRE(done);
        CHECK(rig.Holds(1, 1));
        if (end != End::Destroy) {
            REQUIRE(rig.Tick(0.125));
            CHECK(rig.Holds(1, 1));
        }
    }
}

// 주 재생을 바꾸거나 끝내도 후처리의 구간은 이어진다.
TEST(SkeletalMeshPostEvent_MainPlaybackChanges) {
    PostEventRig rig;
    REQUIRE(rig.PlayToHold() && rig.UseGraph(rig.NewGraph(), OtherGraphAsset) &&
            rig.Tick(ShortFrame) && rig.SetGraph(AssetId{}) &&
            rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.Holds(1, 0) && rig.IsPostPlaying());
    // 0.6875초에서 0.8125초가 되고, 그다음 갱신에서 끝난다.
    REQUIRE(rig.Tick(0.125) && rig.Tick(ShortFrame));
    CHECK(rig.Holds(1, 1));
}

// 주 재생의 처리기가 끄면 이번 프레임의 후처리 이벤트는 나오지 않는다. 앞서 시작한 구간은 끝난다.
TEST(SkeletalMeshPostEvent_StoppedByTheMainPlayback) {
    for (const bool duringHold : {false, true}) {
        PostEventRig rig;
        GraphSpec main;
        main.withEvents = true;
        const StringView trigger = duringHold ? "swing" : "step";
        const Name triggerName = rig.N(trigger);
        const Phase triggerPhase = duringHold ? Phase::Ended : Phase::Triggered;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
            if (event.name == triggerName && event.phase == triggerPhase) {
                c.SetPostProcessEnabled(false);
            }
        };
        REQUIRE(rig.ready && rig.OnEvent(act) && rig.UseGraph(main) && rig.UsePost(Eventful()));
        if (duringHold) {
            // 후처리를 0.0625초 늦춰 swing이 끝날 때 hold가 진행 중이게 한다.
            REQUIRE(rig.SetPost(AssetId{}) && rig.Tick(0.0625) && rig.UsePost(Eventful()) &&
                    rig.Tick(0.5625));
            CHECK(rig.Holds(1, 0));
            // 0.75초를 지난 다음 갱신에서 swing이 끝난다. 후처리는 0.734375초다.
            REQUIRE(rig.Tick(0.15625) && rig.CountOf(Phase::Ended, "swing") == 0 &&
                    rig.Tick(0.015625));
            CHECK(rig.CountOf(Phase::Ended, "swing") == 1 && rig.Holds(1, 1));
        } else {
            REQUIRE(rig.Tick(PastNudge));
            CHECK(rig.CountOf(Phase::Triggered, "nudge") == 0 && rig.Holds(0, 0));
        }

        CHECK(!rig.IsPostPlaying());
    }
}

// 후처리의 처리기 안에서 끄거나 바꾸거나 없앤다. 이번 목록은 끝까지 나오고 끝은 한 번이다.
TEST(SkeletalMeshPostEvent_ChangeInsideHandler) {
    enum class Change : uint8 {
        Disable,
        OtherGraph,
        NewData,
        NoMesh,
        Destroy
    };
    for (const Change change :
         {Change::Disable, Change::OtherGraph, Change::NewData, Change::NoMesh, Change::Destroy}) {
        PostEventRig rig;
        REQUIRE(rig.ready);
        const GraphData edited = rig.NewPost(Eventful());
        const GraphData other = rig.NewPost(Eventful(), OtherPostAsset);
        const auto otherReference = rig.GraphReference(OtherPostAsset);
        const SoftObjectRef<SkinnedAsset> noMesh(rig.fixture.allocator);
        const Name hold = rig.N("hold");
        REQUIRE(edited && other);
        uint32 changed = 0;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
            if (event.name != hold || event.phase != Phase::Began || changed != 0) {
                return;
            }

            bool done = false;
            switch (change) {
            case Change::Disable:
                c.SetPostProcessEnabled(false);
                done = !c.IsPostProcessPlaying();
                break;
            case Change::OtherGraph:
                done = c.SetPostProcessGraph(otherReference).IsOk() &&
                       c.ApplyLoadedPostProcessGraph(OtherPostAsset, other).IsOk();
                break;
            case Change::NewData:
                done = c.ApplyLoadedPostProcessGraph(PostAsset, edited).IsOk();
                break;
            case Change::NoMesh:
                done = c.SetSkinnedAsset(noMesh).IsOk();
                break;
            case Change::Destroy:
                done = rig.fixture.world->DestroyComponent(rig.component).IsOk();
                break;
            }

            changed += done ? 1 : 0;
        };
        REQUIRE(rig.OnEvent(act) && rig.UseGraph() && rig.UsePost(Eventful()) &&
                rig.Tick(DuringHold));
        CHECK(changed == 1);
        if (change == Change::Destroy) {
            REQUIRE(rig.fixture.world->Tick(0.0));
            CHECK(rig.Holds(1, 1));
            continue;
        }

        CHECK(rig.recorder.Are({Fired({}, Phase::Triggered, rig.N("nudge")),
                                Fired({}, Phase::Began, hold), Fired({}, Phase::Ticked, hold),
                                Fired({}, Phase::Ended, hold)}));
        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.Holds(1, 1));
        const bool plays = change == Change::OtherGraph || change == Change::NewData;
        CHECK(rig.IsPostPlaying() == plays);
        // 새 그래프는 처음부터 돈다.
        REQUIRE(rig.Tick(PastNudge));
        CHECK(rig.CountOf(Phase::Triggered, "nudge") == (plays ? 2u : 1u));
    }
}

// 구간의 끝을 받은 처리기가 다시 켜도 앞의 끝은 한 번이고 새로 도는 것이 남는다.
TEST(SkeletalMeshPostEvent_RestartWhileEnding) {
    PostEventRig rig;
    const GraphData other = rig.NewPost({}, OtherPostAsset);
    const auto reference = rig.GraphReference(OtherPostAsset);
    const Name hold = rig.N("hold");
    bool restarted = false;
    auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.name == hold && event.phase == Phase::Ended && !restarted) {
            c.SetPostProcessEnabled(true);
            restarted = c.SetPostProcessGraph(reference).IsOk() &&
                        c.ApplyLoadedPostProcessGraph(OtherPostAsset, other).IsOk();
        }
    };
    REQUIRE(other && rig.OnEvent(act) && rig.PlayToHold());
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPostProcessEnabled(false);
        return true;
    }));
    CHECK(restarted && rig.Holds(1, 1));
    CHECK(rig.IsPostPlaying() && rig.LoadedPost() == other.Get());
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.Holds(1, 1) && rig.IsArm(CalmArm + PostArm));
}

// 이벤트를 내지 않는 동안 지난 것은 나중에도 나오지 않는다.
TEST(SkeletalMeshPostEvent_Suppressed) {
    PostEventRig rig;
    const auto suppress = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetSuppressNotifyEventDispatch(value);
            return true;
        });
    };
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost(Eventful()) && suppress(true) &&
            rig.Tick(PastNudge));
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsArm(CalmArm + PostArm));
    REQUIRE(suppress(false) && rig.Tick(PastNudge));
    CHECK(rig.CountOf(Phase::Triggered, "nudge") == 0 && rig.Holds(1, 0));
}

// 보이지 않아 주 재생을 멈추면 후처리도 멈춘다. 컴포지션이 돌고 있어 그것만 진행하는 동안에는
// 구간도 끝낸다. 재생하는 것이 없으면 아무 일도 하지 않는다. 주 재생의 규칙과 같다.
TEST(SkeletalMeshPostEvent_Hidden) {
    for (const bool hasComposition : {false, true}) {
        PostEventRig rig;
        const MutableComposition data = rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, FastestArm);
        REQUIRE(data && rig.PlayToHold() &&
                (!hasComposition || (rig.Apply(Attack, data) && !rig.Play(Attack).IsNull())));
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(
                VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered);
            return true;
        }) && rig.Tick(ShortFrame));
        const usize ended = hasComposition ? 1 : 0;
        CHECK(rig.Holds(1, ended) && rig.IsPostPlaying());
        // 멈춘 동안 시간이 흐르지 않아 다시 돌면 hold 안이다.
        rig.fixture.world->SetDedicatedServer(false);
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
            return true;
        }) && rig.Tick(ShortFrame));
        CHECK(rig.Holds(1 + ended, ended));
    }
}

// 메시의 새 판이 와서 주 재생의 구간을 끝낼 때 처리기가 후처리를 먼저 다시 시작한다. 후처리의 앞
// 구간도 그때 끝나고 새 재생의 구간과 이어지지 않는다.
TEST(SkeletalMeshPostEvent_RestartBeforeItsEnd) {
    PostEventRig rig;
    GraphSpec main;
    main.withEvents = true;
    const GraphData post = rig.NewPost(Eventful());
    const Name swing = rig.N("swing");
    bool restarted = false;
    auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.name == swing && event.phase == Phase::Ended && !restarted) {
            restarted =
                c.ApplyLoadedPostProcessGraph(PostAsset, post).IsOk() && c.IsPostProcessPlaying();
        }
    };
    REQUIRE(rig.ready && post && rig.OnEvent(act) && rig.UseGraph(main) && rig.UsePost(post) &&
            rig.Tick(DuringHold));
    REQUIRE(rig.CountOf(Phase::Began, "swing") == 1 && rig.Holds(1, 0));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(restarted && rig.Holds(1, 1) && rig.IsPostPlaying());
    REQUIRE(rig.Tick(DuringHold));
    CHECK(rig.Holds(2, 1));
}

// leader를 걸 때 구간의 끝을 받은 처리기가 leader를 도로 끊거나 컴포넌트를 없앤다. 끝은 leader와
// follower를 다 바꾼 뒤에 온다.
TEST(SkeletalMeshPostEvent_ChangeWhileFollowing) {
    for (const bool destroys : {false, true}) {
        PostEventRig rig;
        const ObjectHandle leader = rig.fixture.AddMesh();
        const ObjectHandle follower = rig.fixture.AddMesh();
        World& world = *rig.fixture.world;
        const auto follow = [&](ObjectHandle component, ObjectHandle target) noexcept {
            auto set = world.With<SkeletalMeshComponent>(
                component, [&](SkeletalMeshComponent& c) noexcept {
                    return c.SetLeaderPoseComponent(target).IsOk();
                });
            return set && set.Value();
        };
        const auto leaderOf = [&](ObjectHandle component) noexcept {
            auto found =
                world.With<SkeletalMeshComponent>(component, [](SkeletalMeshComponent& c) noexcept {
                    return c.LeaderPoseComponent();
                });
            return found ? found.Value() : ObjectHandle{};
        };
        const Name hold = rig.N("hold");
        bool settled = false;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
            if (event.name != hold || event.phase != Phase::Ended) {
                return;
            }

            settled = c.LeaderPoseComponent() == leader && leaderOf(follower) == leader;
            settled = settled && (destroys ? world.DestroyComponent(rig.component).IsOk()
                                           : c.SetLeaderPoseComponent({}).IsOk());
        };
        REQUIRE(rig.ready && !leader.IsNull() && !follower.IsNull() && rig.OnEvent(act) &&
                rig.PlayToHold() && follow(follower, rig.component));
        REQUIRE(follow(rig.component, leader));
        CHECK(settled && rig.Holds(1, 1) && leaderOf(follower) == leader);
        if (destroys) {
            REQUIRE(world.Tick(ShortFrame));
            CHECK(rig.Holds(1, 1) && leaderOf(follower) == leader);
            continue;
        }

        CHECK(leaderOf(rig.component).IsNull());
        REQUIRE(rig.ApplyPost(rig.NewPost(Eventful())) && rig.Tick(ShortFrame));
        CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm));
    }
}

} // namespace skeletal_mesh_post_process_event_tests_file
} // namespace rocks::test
