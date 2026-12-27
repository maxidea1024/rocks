#include "AnimationCompositionLoadTestSupport.h"
#include "AnimationGraphLogTestSupport.h"

#include <Base/InitializerList.h>

// 후처리 그래프를 로드하는 시험이다(Docs/Design/AnimationGraph 19.9절). 그래프는 메시의 필드나
// 컴포넌트의 참조에서 온다.
namespace rocks::test {
namespace skeletal_mesh_post_process_load_tests_file {

using namespace composition_load_fixture;
using graph_component_fixture::GraphLogCapture;

constexpr StringView PostStrength = "PostProcess/Strength";

struct PostLoadRig : LoadRig {
    bool SetPost(uint64 asset) noexcept {
        const auto reference = Soft<AnimationGraph>(asset);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetPostProcessGraph(reference).IsOk();
        });
    }

    bool Enable(bool value) noexcept {
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            c.SetPostProcessEnabled(value);
            return true;
        });
    }

    // 로드를 기다린다. 다른 것은 다 로드했다.
    bool IsWaiting() noexcept {
        return With(hero, [](SkeletalMeshComponent& c) noexcept {
            return c.IsPostProcessLoadPending() && !c.IsPostProcessPlaying() && !c.IsReadyToStart();
        });
    }

    bool Plays(uint64 asset) noexcept {
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            const AnimationGraphShared* const loaded = c.LoadedPostProcessGraph();
            return c.IsPostProcessPlaying() && c.IsReadyToStart() && loaded != nullptr &&
                   loaded->asset == FixedId(asset);
        });
    }

    // 돌지 않지만 기다리는 것도 없다.
    bool IsIdle() noexcept {
        return With(hero, [](SkeletalMeshComponent& c) noexcept {
            return !c.IsPostProcessPlaying() && !c.IsPostProcessLoadPending() && c.IsReadyToStart();
        });
    }

    // 지금 쓰는 후처리 그래프와 내용이 같은 다른 자료다. 실패하면 null이다.
    SharedPtr<const AnimationGraphShared> CopyPost() noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        const bool copied = made && With(hero, [&](SkeletalMeshComponent& c) noexcept {
                                const AnimationGraphShared* const loaded =
                                    c.LoadedPostProcessGraph();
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

    ErrorCode SetStrength(float value) noexcept {
        const Name name = N(PostStrength);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With(hero, [&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetAnimationParameter(name, value));
            return true;
        });
        return error;
    }

    bool HasStrength(float value) noexcept {
        const Name name = N(PostStrength);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            const Optional<float> found = c.AnimationParameterFloat(name);
            return found && *found == value;
        });
    }
};

TEST(SkeletalMeshPostLoad_FromTheComponent) {
    PostLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.IsIdle());
    const uint32 held = rig.Loader()->Stats().held;
    REQUIRE(rig.SetPost(PostGraph));
    CHECK(rig.IsWaiting());
    REQUIRE(rig.Settle());
    CHECK(rig.Plays(PostGraph) && rig.Loader()->Stats().held == held + 1);
    CHECK(rig.world->Tick(FrameSeconds));

    // 끄면 자리를 놓고, 켜면 다시 로드한다.
    REQUIRE(rig.Enable(false));
    CHECK(rig.IsIdle() && rig.Loader()->Stats().held == held);
    REQUIRE(rig.Enable(true));
    CHECK(rig.IsWaiting());
    REQUIRE(rig.Settle());
    CHECK(rig.Plays(PostGraph));
    // 로드하는 동안 취소한 요청도 남지 않는다.
    REQUIRE(rig.SetPost(0) && rig.SetPost(PostGraph) && rig.SetPost(0));
    CHECK(rig.IsIdle() && rig.Loader()->Stats().pending == 0 && rig.Loader()->Stats().held == held);
}

// 메시의 필드에서 온 그래프다. 다른 메시로 바꾸면 끝난다.
TEST(SkeletalMeshPostLoad_FromTheMesh) {
    PostLoadRig rig;
    REQUIRE(rig.ready && rig.Spawn(PostMesh, rig.hero, rig.recorder) && rig.Settle());
    CHECK(rig.Plays(PostGraph) && rig.world->Tick(FrameSeconds));
    REQUIRE(rig.SetMesh(rig.hero, HeroMesh) && rig.Settle());
    CHECK(rig.IsIdle());
    REQUIRE(rig.SetMesh(rig.hero, PostMesh) && rig.Settle());
    CHECK(rig.Plays(PostGraph));
}

// 메시를 로드하기 전에 준 값은 로드한 뒤에 쓴다. 메시에 후처리 그래프가 없으면 알리고 버린다.
TEST(SkeletalMeshPostLoad_ValuesBeforeTheMesh) {
    for (const uint64 mesh : {PostMesh, HeroMesh}) {
        GraphLogCapture capture;
        PostLoadRig rig;
        REQUIRE(capture.ready && rig.ready && rig.Spawn(mesh, rig.hero, rig.recorder));
        CHECK(rig.SetStrength(2.0f) == ErrorCode::None && rig.HasStrength(2.0f));
        REQUIRE(rig.Settle());
        const bool plays = mesh == PostMesh;
        CHECK(plays ? rig.Plays(PostGraph) : rig.IsIdle());
        CHECK(rig.HasStrength(2.0f) == plays);
        CHECK(capture.Pumped().noPost == (plays ? 0u : 1u) && capture.Pumped().unused == 0);
        CHECK(rig.SetStrength(1.0f) == (plays ? ErrorCode::None : ErrorCode::NotReady));
    }
}

// 로드하지 못하면 알리고 돌지 않는다. 시작을 막지도 않는다.
TEST(SkeletalMeshPostLoad_Failures) {
    GraphLogCapture capture;
    PostLoadRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SpawnHero() && rig.SetPost(EmptyGraph) &&
            rig.Settle());
    CHECK(rig.IsIdle() && capture.Pumped().notLoaded == 1);
    REQUIRE(rig.SetPost(HeroClip) && rig.Settle());
    CHECK(rig.IsIdle() && capture.Pumped().notLoaded == 2);
    // 입력 pose가 없는 그래프는 로드한 뒤에 알린다.
    REQUIRE(rig.SetPost(PoseGraph) && rig.Settle());
    CHECK(rig.IsIdle() && capture.Pumped().badPostInputs == 1);
    REQUIRE(rig.SetPost(Unknown));
    CHECK(rig.IsIdle());

    SoftObjectRef<AnimationGraph> part(rig.allocator);
    REQUIRE(part.TryAssign(FixedId(PostGraph), "Part"));
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetPostProcessGraph(part).IsOk();
    }));
    CHECK(rig.IsIdle() && rig.Loader()->Stats().pending == 0);
    // 같은 에셋의 경로 없는 참조로 바꾸면 돈다.
    REQUIRE(rig.SetPost(PostGraph) && rig.Settle());
    CHECK(rig.Plays(PostGraph));
    // 도는 중에 경로가 생기면 멈추고 자리를 놓는다.
    const uint32 held = rig.Loader()->Stats().held;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetPostProcessGraph(part).IsOk();
    }));
    CHECK(rig.IsIdle() && rig.Loader()->Stats().held == held - 1);
}

// 그래프를 다 읽었어도 고른 레이어까지 로드한 뒤에 시작한다.
TEST(SkeletalMeshPostLoad_WaitsForTheLayer) {
    PostLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.SetPost(LayeredPost) && rig.Settle());
    CHECK(rig.Plays(LayeredPost));
    const SharedPtr<const AnimationGraphShared> graph = rig.CopyPost();
    const Name upper = rig.N("PostProcess/Upper");
    const auto layer = rig.Soft<AnimationGraph>(PoseGraph);
    REQUIRE(graph && rig.SetPost(0) && rig.SetPost(LayeredPost) &&
            rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
                return c.SetAnimationLayer(upper, layer).IsOk() &&
                       c.ApplyLoadedPostProcessGraph(graph->asset, graph).IsOk();
            }));
    // 그래프의 자료만 먼저 왔다.
    CHECK(rig.IsWaiting());
    REQUIRE(rig.Settle());
    CHECK(rig.Plays(LayeredPost) && rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.AnimationLayer(upper) == FixedId(PoseGraph) &&
               !c.IsAnimationLayerLoadPending(upper);
    }));
    CHECK(rig.world->Tick(FrameSeconds));

    // 끄면 고른 것을 기억만 한다. 시작을 막지 않는다.
    REQUIRE(rig.Enable(false));
    CHECK(rig.IsIdle() && rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.AnimationLayer(upper) == FixedId(PoseGraph) &&
               !c.IsAnimationLayerLoadPending(upper);
    }));
    REQUIRE(rig.Enable(true) && rig.Settle());
    CHECK(rig.Plays(LayeredPost));
}

// 후처리 그래프를 정할 메시가 오기 전에 고른 레이어도 기다리는 것으로 본다. 끄면 아니다.
TEST(SkeletalMeshPostLoad_LayerBeforeTheMesh) {
    for (const uint64 mesh : {PostMesh, HeroMesh}) {
        PostLoadRig rig;
        REQUIRE(rig.ready && rig.Spawn(mesh, rig.hero, rig.recorder));
        const Name upper = rig.N("PostProcess/Upper");
        const auto layer = rig.Soft<AnimationGraph>(PoseGraph);
        const auto isPending = [&]() noexcept {
            return rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
                return c.IsAnimationLayerLoadPending(upper);
            });
        };
        REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.IsMeshLoadPending() && c.SetAnimationLayer(upper, layer).IsOk();
        }));
        CHECK(isPending());
        REQUIRE(rig.Enable(false));
        CHECK(!isPending());
        REQUIRE(rig.Enable(true));
        CHECK(isPending());
        REQUIRE(rig.Settle());
        CHECK(!isPending());
    }
}

// 할당에 실패해도 주 재생은 계속되고, 다음에 다시 넣으면 돈다.
TEST(SkeletalMeshPostLoad_AllocationFailures) {
    PostLoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        REQUIRE(rig.SetPost(0));
        rig.failing.FailOnAttempt(attempt);
        const bool chosen = rig.SetPost(PostGraph);
        const bool settled = rig.Settle();
        const bool ticked = rig.world->Tick(FrameSeconds).IsOk();
        const bool failed = rig.failing.Attempts() >= attempt;
        rig.failing.DisableFailure();
        if (!failed) {
            CHECK(chosen && settled && ticked && rig.Plays(PostGraph));
            break;
        }

        ++failures;
        CHECK(settled && rig.world->Tick(FrameSeconds));
    }

    CHECK(failures > 0);
}

} // namespace skeletal_mesh_post_process_load_tests_file
} // namespace rocks::test
