#include "AnimationCompositionLoadTestSupport.h"
#include "AnimationGraphLogTestSupport.h"

#include <Base/InitializerList.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>
#include <WorldIntegration/Components/AnimationMode.h>

// 쿠킹한 애니메이션 그래프를 읽어 컴포넌트가 재생하는 시험이다(Docs/Design/AnimationGraph 15.2,
// 15.3, 15.10절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_load_tests_file {

using namespace composition_load_fixture;
using graph_component_fixture::GraphLogCapture;

bool UseGraph(LoadRig& rig, ObjectHandle component, uint64 asset) noexcept {
    const auto reference = rig.Soft<AnimationGraph>(asset);
    return rig.With(component, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationGraph(reference).IsOk();
    });
}

const AnimationGraphShared* GraphOf(LoadRig& rig, ObjectHandle component) noexcept {
    const AnimationGraphShared* graph = nullptr;
    (void)rig.With(component, [&](SkeletalMeshComponent& c) noexcept {
        graph = c.LoadedAnimationGraph();
        return true;
    });
    return graph;
}

bool IsPlaying(LoadRig& rig, ObjectHandle component) noexcept {
    return rig.With(component, [](SkeletalMeshComponent& c) noexcept {
        return c.IsAnimationGraphPlaying() && !c.IsAnimationGraphLoadPending() &&
               c.IsReadyToStart();
    });
}

// 요청이 기다리는 동안 소유 Actor의 시작을 미룬다.
bool IsWaiting(LoadRig& rig, ObjectHandle component) noexcept {
    return rig.With(component, [](SkeletalMeshComponent& c) noexcept {
        return c.IsAnimationGraphLoadPending() && !c.IsReadyToStart() &&
               !c.IsAnimationGraphPlaying();
    });
}

// 읽은 자료와 메시에 연결한 결과를 같은 에셋을 쓰는 컴포넌트가 나눠 쓴다.
TEST(SkeletalMeshGraphLoad_SharesData) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && UseGraph(rig, rig.hero, HeroGraph));
    CHECK(IsWaiting(rig, rig.hero));
    REQUIRE(rig.Settle());
    CHECK(IsPlaying(rig, rig.hero));
    const AnimationGraphShared* graph = GraphOf(rig, rig.hero);
    REQUIRE(graph != nullptr);
    CHECK(graph->clips.Size() == 1 && graph->skeleton == FixedId(HeroSkeleton) &&
          graph->bindings.Size() == 1);

    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && UseGraph(rig, twin, HeroGraph) && rig.Settle());
    CHECK(IsPlaying(rig, twin) && GraphOf(rig, twin) == graph && graph->bindings.Size() == 1);
    // 한쪽이 놓아도 다른 쪽은 그대로다.
    REQUIRE(UseGraph(rig, rig.hero, 0));
    CHECK(GraphOf(rig, rig.hero) == nullptr && IsPlaying(rig, twin));
    // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// 그래프가 먼저 로드되면 메시를 기다렸다가 재생한다.
TEST(SkeletalMeshGraphLoad_BeforeMesh) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.Spawn(0, rig.hero, rig.recorder) &&
            UseGraph(rig, rig.hero, HeroGraph) && rig.Settle());
    CHECK(GraphOf(rig, rig.hero) != nullptr && !IsPlaying(rig, rig.hero));
    REQUIRE(rig.SetMesh(rig.hero, HeroMesh) && rig.Settle());
    CHECK(IsPlaying(rig, rig.hero));
}

// 로드하는 동안 그래프나 모드를 바꾸면 앞 요청은 쓰지 않는다.
TEST(SkeletalMeshGraphLoad_LatestWins) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && UseGraph(rig, rig.hero, ForeignGraph) &&
            UseGraph(rig, rig.hero, HeroGraph) && rig.Settle());
    const AnimationGraphShared* graph = GraphOf(rig, rig.hero);
    REQUIRE(graph != nullptr);
    CHECK(graph->skeleton == FixedId(HeroSkeleton) && IsPlaying(rig, rig.hero));

    const auto setMode = [&](AnimationMode mode) noexcept {
        return rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationMode(mode);
            return c.AnimationMode() == mode;
        });
    };
    REQUIRE(UseGraph(rig, rig.hero, ForeignGraph));
    CHECK(IsWaiting(rig, rig.hero));
    REQUIRE(setMode(AnimationMode::AnimationSingleNode) && rig.Settle());
    CHECK(GraphOf(rig, rig.hero) == nullptr && !IsWaiting(rig, rig.hero));
    // 참조는 남아 있으므로 모드를 되돌리면 다시 로드한다.
    REQUIRE(setMode(AnimationMode::AnimationGraph));
    CHECK(IsWaiting(rig, rig.hero));
    REQUIRE(rig.Settle());
    CHECK(GraphOf(rig, rig.hero) != nullptr && !IsPlaying(rig, rig.hero));
}

// 읽을 수 없는 그래프, 그래프가 아닌 에셋, 스켈레톤이 다른 그래프는 기록을 남기고 재생하지 않는다.
// 더 기다리지 않으므로 Actor는 시작한다.
TEST(SkeletalMeshGraphLoad_Failures) {
    GraphLogCapture capture;
    LoadRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SpawnHero());
    const auto isReady = [&]() noexcept {
        return rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
            return c.IsReadyToStart() && !c.IsAnimationGraphPlaying();
        });
    };
    REQUIRE(UseGraph(rig, rig.hero, EmptyGraph) && rig.Settle());
    CHECK(capture.Pumped().notLoaded == 1 && isReady() && GraphOf(rig, rig.hero) == nullptr);
    REQUIRE(UseGraph(rig, rig.hero, HeroClip) && rig.Settle());
    CHECK(capture.Pumped().notLoaded == 2 && isReady() && GraphOf(rig, rig.hero) == nullptr);
    REQUIRE(UseGraph(rig, rig.hero, ForeignGraph) && rig.Settle());
    CHECK(capture.Pumped().notLoaded == 2 && capture.Pumped().notPlayed == 1 && isReady() &&
          GraphOf(rig, rig.hero) != nullptr);
    // 다른 그래프를 넣으면 다시 시도한다.
    REQUIRE(UseGraph(rig, rig.hero, HeroGraph) && rig.Settle());
    CHECK(IsPlaying(rig, rig.hero) && capture.Pumped().notPlayed == 1);
}

// 그래프를 기다리는 동안 시작한 컴포지션의 슬롯은 그래프가 정해진 뒤에 본다.
TEST(SkeletalMeshGraphLoad_SlotWarningsWait) {
    for (const uint64 asset : {HeroGraph, EmptyGraph, ForeignGraph}) {
        GraphLogCapture capture;
        LoadRig rig;
        REQUIRE(capture.ready && rig.ready && rig.SpawnHero() && rig.Preload(Wave) &&
                rig.Settle() && UseGraph(rig, rig.hero, asset));
        const Handle wave = rig.Play(Wave);
        REQUIRE(!wave.IsNull() && !rig.IsLoading(wave));
        CHECK(IsWaiting(rig, rig.hero));
        CHECK(capture.Pumped().noSlotNode == 0 && capture.Pumped().noSlotLayer == 0);
        REQUIRE(rig.Settle());
        const bool plays = asset == HeroGraph;
        CHECK(IsPlaying(rig, rig.hero) == plays);
        CHECK(capture.Pumped().noSlotNode == (plays ? 1u : 0u));
        CHECK(capture.Pumped().noSlotLayer == (plays ? 0u : 1u));
    }
}

// 로드하는 것은 (loading)이고, 에셋은 경로로 쓴다.
TEST(SkeletalMeshGraphLoad_TextShowsPaths) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && UseGraph(rig, rig.hero, HeroGraph) &&
            !rig.Play(Attack).IsNull());
    const auto reads = [&](StringView expected, bool showsCompositions) noexcept {
        SkeletalMeshAnimationDescription parts;
        parts.states = false;
        parts.nodes = false;
        parts.compositions = showsCompositions;
        StringBuilder<1024> text(rig.allocator);
        return rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.DescribeAnimation(text, parts).IsOk() && text.View() == expected;
        });
    };
    CHECK(reads("Animation graph: /Game/P92 (loading)\n"
                "Compositions:\n"
                "  /Game/P80 (loading)\n",
                true));
    REQUIRE(rig.Settle());
    CHECK(reads("Animation graph: /Game/P92 (playing)\n"
                "Playbacks:\n"
                "  Clip /Game/P73 100% 0.00/2.00s\n"
                "Compositions:\n"
                "  /Game/P80 Default 0.00s 0%\n",
                true));

    const auto clip = rig.Soft<AnimationAsset>(HeroClip);
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(clip, true).IsOk();
    }));
    CHECK(reads("Single animation: /Game/P73 (loading)\n", false));
    REQUIRE(rig.Settle());
    CHECK(reads("Single animation: /Game/P73 0.00/2.00s\n", false));
}

} // namespace skeletal_mesh_animation_graph_load_tests_file
} // namespace rocks::test
