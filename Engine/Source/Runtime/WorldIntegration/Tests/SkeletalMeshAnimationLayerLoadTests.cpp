#include "AnimationCompositionLoadTestSupport.h"
#include "AnimationGraphLogTestSupport.h"

#include <WorldIntegration/Components/AnimationLayerChoice.h>
#include <WorldIntegration/Components/AnimationLayerState.h>
#include <WorldIntegration/Components/AnimationMode.h>

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

// 고른 레이어의 그래프를 로드하는 시험이다(Docs/Design/AnimationGraph 19.8절).
namespace rocks::test {
namespace skeletal_mesh_animation_layer_load_tests_file {

using namespace composition_load_fixture;
using graph_component_fixture::GraphLogCapture;

struct LayerLoadRig : LoadRig {
    bool UseGraph(uint64 asset = LayeredGraph) noexcept {
        const auto reference = Soft<AnimationGraph>(asset);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationGraph(reference).IsOk();
        });
    }

    bool Choose(StringView layer, uint64 asset) noexcept {
        const auto reference = Soft<AnimationGraph>(asset);
        const Name name = N(layer);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationLayer(name, reference).IsOk();
        });
    }

    bool ChooseBoth(uint64 upper, uint64 lower) noexcept {
        const auto upperGraph = Soft<AnimationGraph>(upper);
        const auto lowerGraph = Soft<AnimationGraph>(lower);
        const AnimationLayerChoice both[] = {{N("Upper"), &upperGraph}, {N("Lower"), &lowerGraph}};
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationLayers(both).IsOk();
        });
    }

    // 고른 것이 asset(0이면 기본 그래프)이고 로드를 기다리는지가 pending인지다.
    bool Has(StringView layer, uint64 asset, bool pending) noexcept {
        const Name name = N(layer);
        const AssetId expected = asset != 0 ? FixedId(asset) : AssetId{};
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.AnimationLayer(name) == expected &&
                   c.IsAnimationLayerLoadPending(name) == pending;
        });
    }

    bool IsPlaying() noexcept {
        return With(hero,
                    [](SkeletalMeshComponent& c) noexcept { return c.IsAnimationGraphPlaying(); });
    }

    // 지금 재생하는 그래프와 내용이 같은 다른 자료다. 실패하면 null이다.
    SharedPtr<const AnimationGraphShared> CopyGraph() noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        const bool copied = made && With(hero, [&](SkeletalMeshComponent& c) noexcept {
                                const AnimationGraphShared* const loaded = c.LoadedAnimationGraph();
                                if (loaded == nullptr) {
                                    return false;
                                }

                                AnimationGraphShared& copy = *made.Value();
                                copy.asset = loaded->asset;
                                copy.skeleton = loaded->skeleton;
                                copy.program = loaded->program;
                                return copy.clips.TryAppend(loaded->clips.View()) &&
                                       copy.graphs.TryAppend(loaded->graphs.View());
                            });
        return copied ? SharedPtr<const AnimationGraphShared>(Move(made.Value()))
                      : SharedPtr<const AnimationGraphShared>();
    }

    bool ApplyGraph(const SharedPtr<const AnimationGraphShared>& graph) noexcept {
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedAnimationGraph(graph->asset, graph).IsOk() &&
                   c.LoadedAnimationGraph() == graph.Get();
        });
    }

    bool IsReady() noexcept {
        return With(hero, [](SkeletalMeshComponent& c) noexcept { return c.IsReadyToStart(); });
    }

    bool SetMode(AnimationMode mode) noexcept {
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationMode(mode);
            return true;
        });
    }
};

// 그래프를 다 읽었어도 고른 레이어까지 로드한 뒤에 시작한다.
TEST(SkeletalMeshLayerLoad_TheGraphWaits) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph() && rig.Settle() && rig.IsPlaying());
    const SharedPtr<const AnimationGraphShared> graph = rig.CopyGraph();
    REQUIRE(graph && rig.UseGraph(0) && rig.UseGraph() && rig.Choose("Upper", PoseGraph));
    // 그래프의 자료만 먼저 왔다.
    REQUIRE(rig.ApplyGraph(graph));
    CHECK(rig.Has("Upper", PoseGraph, true) && !rig.IsReady() && !rig.IsPlaying());
    REQUIRE(rig.Settle());
    CHECK(rig.Has("Upper", PoseGraph, false) && rig.IsReady() && rig.IsPlaying());
}

// 재생하는 동안 바꾸면 옛 레이어로 계속 돈다.
TEST(SkeletalMeshLayerLoad_WhilePlaying) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph() && rig.Settle() && rig.IsPlaying());
    REQUIRE(rig.Choose("Upper", PoseGraph));
    CHECK(rig.Has("Upper", PoseGraph, true) && rig.IsPlaying() && !rig.IsReady());
    // 주 그래프의 새 판도 로드하는 레이어를 기다리지 않고 바로 이어서 시작한다.
    const SharedPtr<const AnimationGraphShared> graph = rig.CopyGraph();
    REQUIRE(graph && rig.ApplyGraph(graph));
    CHECK(rig.Has("Upper", PoseGraph, true) && rig.IsPlaying());
    REQUIRE(rig.world->Tick(FrameSeconds) && rig.Settle() && rig.world->Tick(FrameSeconds));
    CHECK(rig.Has("Upper", PoseGraph, false) && rig.IsPlaying() && rig.IsReady());

    // 메시를 바꿔도 기다리지 않는다. 로드하는 레이어가 있어도 같다.
    const SharedPtr<const SkinnedMeshShared> mesh = rig.NewHeroMeshCopy();
    REQUIRE(mesh && rig.Choose("Lower", PoseGraph) &&
            rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
                return c.ApplyLoadedSkinnedMesh(FixedId(HeroMesh), mesh).IsOk();
            }));
    CHECK(rig.Has("Lower", PoseGraph, true) && rig.IsPlaying());
    REQUIRE(rig.Settle());
    CHECK(rig.Has("Upper", PoseGraph, false) && rig.Has("Lower", PoseGraph, false));
}

// 로드하지 못한 것은 버린다. 같은 묶음의 나머지는 바뀐다.
TEST(SkeletalMeshLayerLoad_Failures) {
    GraphLogCapture capture;
    LayerLoadRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SpawnHero() && rig.UseGraph() &&
            rig.ChooseBoth(EmptyGraph, PoseGraph));
    // 묶음의 하나라도 기다리면 둘 다 기다린다.
    CHECK(rig.Has("Upper", EmptyGraph, true) && rig.Has("Lower", PoseGraph, true));
    REQUIRE(rig.Settle());
    CHECK(rig.Has("Upper", 0, false) && rig.Has("Lower", PoseGraph, false) && rig.IsPlaying());
    CHECK(capture.Pumped().notLoaded == 1 && capture.Pumped().layerRejected == 0);

    // 그래프가 아닌 에셋과 스켈레톤이 다른 그래프다.
    REQUIRE(rig.Choose("Lower", HeroClip) && rig.Settle());
    CHECK(rig.Has("Lower", PoseGraph, false) && capture.Pumped().notLoaded == 2);
    REQUIRE(rig.Choose("Lower", ForeignGraph) && rig.Settle());
    CHECK(rig.Has("Lower", PoseGraph, false) && capture.Pumped().layerRejected == 1);
    // 매니페스트에 없으면 부탁한 자리에서 버린다.
    REQUIRE(rig.Choose("Lower", Unknown));
    CHECK(rig.Has("Lower", PoseGraph, false) && rig.IsPlaying() && rig.IsReady());
}

#if ROCKS_WITH_EDITOR_DATA
// 편집기에는 로드하지 못한 것도 답한다. 다시 고르면 잊는다.
TEST(SkeletalMeshLayerLoad_FailuresAreShown) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph() && rig.Settle());
    const Name upper = rig.N("Upper");
    const auto stateOf = [&]() noexcept {
        AnimationLayerState state;
        CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            state = c.DebugAnimationLayer(upper);
            return true;
        }));
        return state;
    };
    REQUIRE(rig.Choose("Upper", HeroClip));
    CHECK(stateOf().placement == AnimationLayerPlacement::Pending);
    REQUIRE(rig.Settle());
    CHECK(stateOf().placement == AnimationLayerPlacement::LoadFailed &&
          stateOf().error != ErrorCode::None);
    // 매니페스트에 없으면 부탁한 자리에서 안다.
    REQUIRE(rig.Choose("Upper", Unknown));
    CHECK(stateOf().placement == AnimationLayerPlacement::LoadFailed);
    REQUIRE(rig.Choose("Upper", PoseGraph) && rig.Settle() && rig.world->Tick(FrameSeconds));
    CHECK(stateOf().placement == AnimationLayerPlacement::Playing &&
          stateOf().playing == FixedId(PoseGraph) && stateOf().error == ErrorCode::None);
    REQUIRE(rig.Choose("Upper", Unknown) && rig.Choose("Upper", 0));
    CHECK(stateOf().placement != AnimationLayerPlacement::LoadFailed);
}
#endif

// 바꾸거나 되돌린 레이어의 로드 자리는 놓는다.
TEST(SkeletalMeshLayerLoad_ReleasesSlots) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph() && rig.Settle());
    const uint32 held = rig.Loader()->Stats().held;
    REQUIRE(rig.ChooseBoth(PoseGraph, PoseGraph) && rig.Settle());
    CHECK(rig.Loader()->Stats().held == held + 2);
    REQUIRE(rig.Choose("Upper", HeroGraph) && rig.Settle());
    CHECK(rig.Has("Upper", HeroGraph, false) && rig.Loader()->Stats().held == held + 2);
    REQUIRE(rig.Choose("Upper", 0));
    CHECK(rig.Loader()->Stats().held == held + 1);
    // 로드하는 동안 취소한 요청도 남지 않는다.
    REQUIRE(rig.Choose("Upper", PoseGraph) && rig.Choose("Upper", 0));
    CHECK(rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == held + 1);
    REQUIRE(rig.UseGraph(HeroGraph) && rig.Settle());
    CHECK(rig.Has("Lower", 0, false) && rig.Loader()->Stats().held == held);
}

// 방식을 바꾸면 자리를 놓고, 돌아오면 다시 로드한 뒤 고른 레이어로 시작한다.
TEST(SkeletalMeshLayerLoad_ModesLoadAgain) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph() && rig.Choose("Upper", PoseGraph) &&
            rig.Settle() && rig.IsPlaying());
    const uint32 held = rig.Loader()->Stats().held;
    REQUIRE(rig.SetMode(AnimationMode::AnimationSingleNode));
    CHECK(rig.Has("Upper", PoseGraph, false) && rig.Loader()->Stats().held == held - 2);
    // 기억만 하는 레이어는 시작을 막지 않는다.
    CHECK(rig.IsReady());
    REQUIRE(rig.SetMode(AnimationMode::AnimationGraph));
    CHECK(rig.Has("Upper", PoseGraph, true) && !rig.IsPlaying());
    REQUIRE(rig.Settle());
    CHECK(rig.Has("Upper", PoseGraph, false) && rig.IsPlaying() &&
          rig.Loader()->Stats().held == held);
}

// 할당에 실패하면 옛 레이어가 그대로다.
TEST(SkeletalMeshLayerLoad_AllocationFailures) {
    LayerLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.UseGraph(PoseGraph) && rig.Settle());
    const SharedPtr<const AnimationGraphShared> layer = rig.CopyGraph();
    REQUIRE(layer && rig.UseGraph() && rig.Settle() && rig.world->Tick(FrameSeconds));
    // 고르기와 로드 부탁이다.
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        rig.failing.FailOnAttempt(attempt);
        const bool chosen = rig.Choose("Upper", PoseGraph);
        const bool failed = rig.failing.Attempts() >= attempt;
        rig.failing.DisableFailure();
        if (!failed) {
            CHECK(chosen);
            break;
        }

        ++failures;
        CHECK(rig.IsPlaying() && (chosen || rig.Has("Upper", 0, false)));
        REQUIRE(rig.Choose("Upper", 0));
    }

    CHECK(failures > 0);
    // 연결, 클립의 목록, 새 단위다.
    failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(rig.Choose("Upper", 0) && rig.world->Tick(FrameSeconds) &&
                rig.Choose("Upper", PoseGraph));
        const Name upper = rig.N("Upper");
        rig.failing.FailOnAttempt(attempt);
        const bool applied = rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedAnimationLayer(upper, layer->asset, layer).IsOk();
        });
        const bool failed = rig.failing.Attempts() >= attempt;
        rig.failing.DisableFailure();
        CHECK(applied && rig.IsPlaying());
        if (!failed) {
            break;
        }

        failures += rig.Has("Upper", 0, false) ? 1 : 0;
        CHECK(rig.world->Tick(FrameSeconds));
    }

    CHECK(failures > 0 && rig.Has("Upper", PoseGraph, false) && rig.Settle() &&
          rig.world->Tick(FrameSeconds));
}

} // namespace skeletal_mesh_animation_layer_load_tests_file
} // namespace rocks::test
