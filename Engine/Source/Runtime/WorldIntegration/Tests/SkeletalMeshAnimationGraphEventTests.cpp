#include "AnimationGraphComponentRig.h"

#include <Core/Move.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프의 이벤트다(Docs/Design/AnimationGraph 9.3, 15.5, 15.6절). withEvents인
// 그래프에는 0.25초의 step과 0.5–0.75초의 swing이 있다.
namespace rocks::test {
namespace skeletal_mesh_animation_graph_event_tests_file {

using namespace graph_component_fixture;

// swing이 진행 중인 시각이다.
constexpr double DuringSwing = 0.625;
// 시작부터 여기까지면 step을 지난다.
constexpr double PastStep = 0.3125;

GraphSpec Eventful() noexcept {
    GraphSpec spec;
    spec.withEvents = true;
    return spec;
}

struct EventRig : GraphRig {
    // step과 swing을 한 번씩 시작한 그래프를 재생한다.
    bool PlayToSwing() noexcept {
        return ready && UseGraph(Eventful()) && Tick(DuringSwing) &&
               CountOf(Phase::Triggered, "step") == 1 && Swings(1, 0);
    }

    bool Swings(usize began, usize ended) noexcept {
        return CountOf(Phase::Began, "swing") == began && CountOf(Phase::Ended, "swing") == ended;
    }
};

TEST(SkeletalMeshGraphEvent_Plays) {
    EventRig rig;
    REQUIRE(rig.PlayToSwing());
    CHECK(rig.recorder.Are({Fired({}, Phase::Triggered, rig.N("step")),
                            Fired({}, Phase::Began, rig.N("swing")),
                            Fired({}, Phase::Ticked, rig.N("swing"))}));
    REQUIRE(rig.Tick(0.1875) && rig.Tick(0.0625));
    CHECK(rig.Swings(1, 1));
    // 한 바퀴를 돌면 다시 나온다.
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 2 && rig.Swings(1, 1));
}

// 그래프의 블렌드 안에 있는 클립의 이벤트도 나온다.
TEST(SkeletalMeshGraphEvent_InsideBlend) {
    EventRig rig;
    GraphSpec spec;
    spec.usesBlend = true;
    REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 && rig.IsArm(SlowArm));
}

// 시작할 때 걸친 구간은 다음 프레임에 한 번 시작한다. 메시의 새 판이 오면 옛 끝이 새 시작보다
// 먼저고, 그 처리기는 새 메시를 본다.
TEST(SkeletalMeshGraphEvent_SpansStart) {
    EventRig rig;
    REQUIRE(rig.ready);
    const MutableGraph graph = rig.NewGraph();
    REQUIRE(graph);
    rig.AddGraphEvent(graph->clips[0], "hold", 0.0f, 0.5f);
    const SkinnedMeshShared* seen = nullptr;
    auto observe = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        seen = event.phase == Phase::Ended ? c.LoadedSkinnedMesh() : seen;
    };
    REQUIRE(rig.OnEvent(observe) && rig.UseGraph(graph));
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Tick(0.25));
    const Name hold = rig.N("hold");
    const Seen began = Fired({}, Phase::Began, hold);
    const Seen ticked = Fired({}, Phase::Ticked, hold);
    const Seen ended = Fired({}, Phase::Ended, hold);
    CHECK(rig.recorder.Are({began, ticked}));

    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.recorder.Are({began, ticked, ended}));
    CHECK(seen != nullptr && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.LoadedSkinnedMesh() == seen;
    }));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.recorder.Are({began, ticked, ended, began, ticked}));
}

// 재생이 끝나는 까닭과 상관없이 진행 중인 구간은 한 번 끝난다.
TEST(SkeletalMeshGraphEvent_EndsOnce) {
    enum class End : uint8 {
        OtherGraph,
        EmptyGraph,
        NewData,
        SingleClip,
        NoMesh,
        NewMesh,
        Destroy
    };
    for (const End end : {End::OtherGraph, End::EmptyGraph, End::NewData, End::SingleClip,
                          End::NoMesh, End::NewMesh, End::Destroy}) {
        EventRig rig;
        REQUIRE(rig.PlayToSwing());
        bool done = false;
        switch (end) {
        case End::OtherGraph:
            done = rig.SetGraph(OtherGraphAsset);
            break;
        case End::EmptyGraph:
            done = rig.SetGraph(AssetId{});
            break;
        case End::NewData:
            done = rig.ApplyGraphError(rig.NewGraph(Eventful())) == ErrorCode::None;
            break;
        case End::SingleClip:
            done = rig.PlayEventClip();
            break;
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
        CHECK(rig.Swings(1, 1));
        if (end != End::Destroy) {
            REQUIRE(rig.Tick(0.125));
            CHECK(rig.Swings(1, 1));
        }
    }

    // 끄기만 하면 이어진다.
    EventRig rig;
    REQUIRE(rig.PlayToSwing() && rig.Enable(false) && rig.Tick(0.5));
    CHECK(rig.Swings(1, 0));
    REQUIRE(rig.Enable(true) && rig.Tick(0.1875) && rig.Tick(0.0625));
    CHECK(rig.Swings(1, 1));
}

// World를 내리는 동안에는 구간의 끝을 알리지 않는다.
TEST(SkeletalMeshGraphEvent_WorldShutdown) {
    EventRig rig;
    REQUIRE(rig.PlayToSwing() && rig.fixture.world->Shutdown());
    CHECK(rig.Swings(1, 0));
}

// 처리기 안에서 재생을 바꾸거나 컴포넌트를 없앤다. 이번 목록은 옛 자료로 끝까지 나오고 끝은 한
// 번이다.
TEST(SkeletalMeshGraphEvent_ChangeInsideHandler) {
    enum class Change : uint8 {
        Graph,
        SingleClip,
        NoMesh,
        NewMesh,
        Destroy
    };
    for (const Change change :
         {Change::Graph, Change::SingleClip, Change::NoMesh, Change::NewMesh, Change::Destroy}) {
        EventRig rig;
        REQUIRE(rig.ready);
        const GraphData other = rig.NewGraph(Eventful());
        const auto otherGraph = rig.GraphReference(OtherGraphAsset);
        const auto clip = rig.EventClip();
        const auto clipReference = rig.Reference(mesh_fixture::ClipAsset);
        const SoftObjectRef<SkinnedAsset> noMesh(rig.fixture.allocator);
        const auto newMesh = rig.assets.ReadWithLods(rig.fixture.allocator, 1, 0, SkeletonAsset);
        REQUIRE(other && clip && newMesh);
        uint32 changed = 0;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
            if (event.phase != Phase::Began || changed != 0) {
                return;
            }

            switch (change) {
            case Change::Graph:
                changed += c.SetAnimationGraph(otherGraph).IsOk() &&
                                   c.ApplyLoadedAnimationGraph(OtherGraphAsset, other).IsOk()
                               ? 1
                               : 0;
                break;
            case Change::SingleClip:
                changed += c.PlayAnimation(clipReference, true).IsOk() &&
                                   c.ApplyLoadedClip(mesh_fixture::ClipAsset, clip).IsOk()
                               ? 1
                               : 0;
                break;
            case Change::NoMesh:
                changed += c.SetSkinnedAsset(noMesh).IsOk() ? 1 : 0;
                break;
            case Change::NewMesh:
                changed += c.ApplyLoadedSkinnedMesh(HeroAsset, newMesh).IsOk() ? 1 : 0;
                break;
            case Change::Destroy:
                changed += rig.fixture.world->DestroyComponent(rig.component).IsOk() ? 1 : 0;
                break;
            }
        };
        REQUIRE(rig.OnEvent(act) && rig.UseGraph(Eventful()) && rig.Tick(DuringSwing));
        CHECK(changed == 1);
        if (change == Change::Destroy) {
            REQUIRE(rig.fixture.world->Tick(0.0));
            CHECK(rig.Swings(1, 1));
            continue;
        }

        const Name swing = rig.N("swing");
        CHECK(rig.recorder.Are({Fired({}, Phase::Triggered, rig.N("step")),
                                Fired({}, Phase::Began, swing), Fired({}, Phase::Ticked, swing),
                                Fired({}, Phase::Ended, swing)}));
        CHECK(rig.IsGraphPlaying() == (change == Change::Graph || change == Change::NewMesh));
        CHECK(rig.IsPlaying() == (change == Change::SingleClip));
        CHECK(change != Change::Graph || rig.Loaded() == other.Get());
        // 새 재생은 처음부터다.
        REQUIRE(rig.Tick(PastStep));
        CHECK(rig.CountOf(Phase::Triggered, "step") == (change == Change::NoMesh ? 1u : 2u));
        CHECK(rig.Swings(1, 1));
    }
}

// 구간의 끝을 받은 처리기가 다시 바꾼다. 처리기가 정한 것이 남는다.
TEST(SkeletalMeshGraphEvent_ChangeInsideEnd) {
    for (const bool replacesData : {false, true}) {
        for (const bool toClip : {false, true}) {
            EventRig rig;
            REQUIRE(rig.ready);
            const GraphData again = rig.NewGraph();
            const auto graph = rig.GraphReference(GraphAsset);
            const auto clip = rig.EventClip();
            const auto clipReference = rig.Reference(mesh_fixture::ClipAsset);
            REQUIRE(again && clip);
            uint32 changed = 0;
            auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
                if (event.phase != Phase::Ended) {
                    return;
                }

                const bool done = toClip
                                      ? c.PlayAnimation(clipReference, true).IsOk() &&
                                            c.ApplyLoadedClip(mesh_fixture::ClipAsset, clip).IsOk()
                                      : c.SetAnimationGraph(graph).IsOk() &&
                                            c.ApplyLoadedAnimationGraph(GraphAsset, again).IsOk();
                changed += done ? 1 : 0;
            };
            REQUIRE(rig.OnEvent(act) && rig.PlayToSwing());
            if (replacesData) {
                REQUIRE(rig.ApplyGraphError(rig.NewGraph(Eventful())) == ErrorCode::None);
            } else {
                REQUIRE(rig.SetGraph(OtherGraphAsset));
            }

            CHECK(changed == 1 && rig.Swings(1, 1));
            CHECK(rig.IsPlaying() == toClip && rig.IsGraphPlaying() == !toClip);
            CHECK(rig.Loaded() == (toClip ? nullptr : again.Get()));
            CHECK(rig.IsArm(toClip ? ReferenceArm : CalmArm));
            CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
                return toClip || c.GetAnimationGraph().asset == GraphAsset;
            }));
        }
    }
}

// suppressNotifyEventDispatch인 프레임의 이벤트는 나중에도 나오지 않는다.
TEST(SkeletalMeshGraphEvent_Suppress) {
    EventRig rig;
    const auto suppress = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetSuppressNotifyEventDispatch(value);
            return true;
        });
    };
    REQUIRE(rig.ready && rig.UseGraph(Eventful()) && suppress(true) && rig.Tick(PastStep) &&
            suppress(false) && rig.Tick(0.125));
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Tick(0.1875));
    CHECK(rig.Swings(1, 0));
}

// 이동이 먼저 진행한 뒤 Tick 전에 그래프를 바꾸면, 아직 내지 않은 이벤트는 버리고 진행 중이던
// 구간만 끝낸다. 그 프레임의 시간은 이미 흘렀다.
TEST(SkeletalMeshGraphEvent_ChangeAfterMover) {
    EventRig rig;
    REQUIRE(rig.ready && rig.SetMode(RootMotionMode::Everything) && rig.PlayToSwing());
    // 다음 바퀴의 step까지 지난다.
    (void)rig.Advance(0.6875);
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    REQUIRE(rig.UseGraph(rig.NewGraph(Eventful()), OtherGraphAsset));
    CHECK(rig.Swings(1, 1));
    REQUIRE(rig.Tick(0.6875));
    CHECK(rig.IsArm(CalmArm) && rig.CountOf(Phase::Triggered, "step") == 1 && rig.Swings(1, 1));
    REQUIRE(rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 2);
}

// 바꾸지 않으면 이동이 진행한 구간의 이벤트를 그 프레임의 Tick이 낸다.
TEST(SkeletalMeshGraphEvent_AfterMover) {
    EventRig rig;
    REQUIRE(rig.ready && rig.SetMode(RootMotionMode::Everything) && rig.UseGraph(Eventful()));
    (void)rig.Advance(PastStep);
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Tick(PastStep));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
}

} // namespace skeletal_mesh_animation_graph_event_tests_file
} // namespace rocks::test
