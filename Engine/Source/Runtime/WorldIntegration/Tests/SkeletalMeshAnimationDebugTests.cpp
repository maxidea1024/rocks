#include "AnimationPostProcessRig.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

// 편집기가 재생을 들여다보고 바꾼다(Docs/Design/AnimationGraph 21.7.2절, 21.7.4절).
namespace rocks::test {
namespace skeletal_mesh_animation_debug_tests_file {

using namespace graph_component_fixture;

using Role = SkeletalMeshGraphRole;

// GraphRig::NewGraph에서 slot을 뺀 그래프의 앞 클립 노드다.
constexpr uint32 CalmNode = 2;
// PostRig::NewPost에서 더하는 클립의 노드다.
constexpr uint32 AddedNode = 5;

struct DebugRig : PostRig {
    ErrorCode TraceError(Role role, AnimationGraphTrace& trace) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.CollectAnimationTrace(role, trace));
            return true;
        });
        return error;
    }

    bool Traces(Role role, AnimationGraphTrace& trace) noexcept {
        return TraceError(role, trace) == ErrorCode::None;
    }

    // 첫 그래프의 첫 파라미터를 Float로 읽은 것이 expected인지다.
    bool IsTraced(Role role, float expected) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const auto value = c.TracedAnimationValue(
                role, 0, AnimationValueRef::Make(AnimationValueTable::Parameter, 0));
            return value && value->AsFloat() == expected;
        });
    }

    bool IsUntraced(Role role) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return !c.TracedAnimationValue(
                role, 0, AnimationValueRef::Make(AnimationValueTable::Parameter, 0));
        });
    }

#if ROCKS_WITH_EDITOR_DATA
    ErrorCode StateError(StringView machine, StringView state) noexcept {
        const Name machineName = N(machine);
        const Name stateName = N(state);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugSetAnimationState(machineName, stateName));
            return true;
        });
        return error;
    }

    bool SetState(StringView machine, StringView state) noexcept {
        return StateError(machine, state) == ErrorCode::None;
    }

    ErrorCode PositionError(StringView graph, uint32 node, double position,
                            const ContentHash& program = {}) noexcept {
        const Name name = graph.IsEmpty() ? Name{} : N(graph);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugSetPlaybackPosition(name, program, node, position));
            return true;
        });
        return error;
    }

    bool SetPosition(StringView graph, uint32 node, double position) noexcept {
        return PositionError(graph, node, position) == ErrorCode::None;
    }
#endif
};

GraphSpec EventfulMain() noexcept {
    GraphSpec spec;
    spec.withEvents = true;
    spec.slot = {};
    return spec;
}

// --- 들여다보기 ---

TEST(SkeletalMeshAnimationTrace_BothGraphs) {
    DebugRig rig;
    AnimationGraphTrace trace(rig.fixture.allocator);
    REQUIRE(rig.ready);
    CHECK(rig.TraceError(Role::Main, trace) == ErrorCode::NotReady && rig.IsUntraced(Role::Main));
    REQUIRE(rig.UseGraph(rig.NewGraph(EventfulMain())) && rig.Set("Speed", 0.25f) &&
            rig.Tick(ShortFrame));
    REQUIRE(rig.Traces(Role::Main, trace));
    CHECK(trace.graphs.Size() == 1 && trace.graphs[0].path.IsNone() &&
          trace.playbacks.Size() == 2 && trace.FindNode(0, CalmNode) != nullptr);
    CHECK(rig.IsTraced(Role::Main, 0.25f));
    // 후처리가 없으면 앞서 모은 것도 지운다.
    CHECK(rig.TraceError(Role::PostProcess, trace) == ErrorCode::NotReady);
    CHECK(trace.graphs.IsEmpty() && trace.nodes.IsEmpty() && trace.playbacks.IsEmpty());
    CHECK(rig.IsUntraced(Role::PostProcess));

    REQUIRE(rig.UsePost() && rig.Set(PostStrength, 0.5f) && rig.Tick(ShortFrame));
    REQUIRE(rig.Traces(Role::PostProcess, trace));
    CHECK(trace.graphs.Size() == 1 && trace.graphs[0].path == rig.N("PostProcess") &&
          trace.FindNode(0, AddedNode) != nullptr);
    CHECK(rig.IsTraced(Role::PostProcess, 0.5f) && rig.IsTraced(Role::Main, 0.25f));

    // 단일 클립을 재생하면 주 그래프는 돌지 않고, 후처리는 돈다.
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode) && rig.Tick(ShortFrame));
    CHECK(rig.TraceError(Role::Main, trace) == ErrorCode::NotReady);
    CHECK(rig.Traces(Role::PostProcess, trace));
}

// LOD 때문에 쉬는 후처리의 마지막 자취는 지금의 것이 아니다.
TEST(SkeletalMeshAnimationTrace_RestingPostProcess) {
    constexpr uint32 LodCount = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    DebugRig rig;
    AnimationGraphTrace trace(rig.fixture.allocator);
    REQUIRE(rig.ready && rig.UseMeshPost({}, -1, LodCount) && rig.UseGraph() && rig.UsePost() &&
            rig.SetPostMaxLod(Detailed) && rig.TickAtLod(Detailed, ShortFrame));
    CHECK(rig.Traces(Role::PostProcess, trace) && rig.IsTraced(Role::PostProcess, 1.0f));
    REQUIRE(rig.TickAtLod(Coarse, ShortFrame) && rig.IsPostPlaying());
    CHECK(rig.TraceError(Role::PostProcess, trace) == ErrorCode::NotReady &&
          rig.IsUntraced(Role::PostProcess));
    CHECK(rig.Traces(Role::Main, trace));
}

#if ROCKS_WITH_EDITOR_DATA

// --- 상태 바꾸기 ---

TEST(SkeletalMeshAnimationDebug_SetsTheState) {
    DebugRig rig;
    PostSpec post;
    post.hasStates = true;
    REQUIRE(rig.PlayStates() && rig.UsePost(post) && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Calm") && rig.IsArm(CalmArm + PostArm));
    REQUIRE(rig.SetState(MainMachine, "Fast"));
    CHECK(rig.IsIn("Calm"));
    REQUIRE(rig.Tick(ShortFrame));
    // 섞지 않는다. 후처리의 상태 기계는 그대로다.
    CHECK(rig.IsIn("Fast") && rig.WeightOf("Fast") == 1.0f && rig.IsArm(FastestArm + PostArm));
    REQUIRE(rig.SetState(PostMachine, "Turn") && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Fast") && rig.IsArm(FastestArm + OtherPostArm));
}

// 다음 갱신 전에 그래프의 새 판이 들어오면 버린다.
TEST(SkeletalMeshAnimationDebug_DropsTheStateWithTheGraph) {
    DebugRig rig;
    REQUIRE(rig.PlayStates() && rig.Tick(ShortFrame) && rig.SetState(MainMachine, "Fast"));
    REQUIRE(rig.ApplyGraphError(rig.NewStateGraph()) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Calm"));
}

TEST(SkeletalMeshAnimationDebug_StateErrors) {
    DebugRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.StateError(MainMachine, "Fast") == ErrorCode::NotReady);
    CHECK(rig.StateError(PostMachine, "Turn") == ErrorCode::NotReady);
    REQUIRE(rig.PlayStates() && rig.Tick(ShortFrame));
    CHECK(rig.StateError(MainMachine, "Nowhere") == ErrorCode::NotFound);
    CHECK(rig.StateError("Other", "Fast") == ErrorCode::NotFound);
    CHECK(rig.StateError(PostMachine, "Turn") == ErrorCode::NotReady);
    REQUIRE(rig.UsePost() && rig.Tick(ShortFrame));
    CHECK(rig.StateError(PostMachine, "Turn") == ErrorCode::NotFound);
}

// LOD 때문에 쉬는 후처리는 바꿀 수 없다. 받아 두면 LOD가 돌아올 때 갑자기 바뀐다.
TEST(SkeletalMeshAnimationDebug_RestingPostProcess) {
    constexpr uint32 LodCount = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    DebugRig rig;
    REQUIRE(rig.ready && rig.UseMeshPost({}, -1, LodCount) && rig.UseGraph() && rig.UsePost() &&
            rig.SetPostMaxLod(Detailed) && rig.TickAtLod(Detailed, ShortFrame));
    CHECK(rig.SetPosition("PostProcess", AddedNode, 0.375));
    CHECK(rig.StateError(PostMachine, "Turn") == ErrorCode::NotFound);
    REQUIRE(rig.TickAtLod(Coarse, ShortFrame) && rig.IsPostPlaying());
    CHECK(rig.PositionError("PostProcess", AddedNode, 0.375) == ErrorCode::NotReady);
    CHECK(rig.StateError(PostMachine, "Turn") == ErrorCode::NotReady);
}

// --- 위치 옮기기 ---

// 건너뛴 구간의 이벤트는 내지 않고, 옮긴 자리부터 진행한다.
TEST(SkeletalMeshAnimationDebug_MovesThePlayback) {
    DebugRig rig;
    PostSpec post;
    post.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewGraph(EventfulMain())) && rig.UsePost(post) &&
            rig.Tick(ShortFrame));
    REQUIRE(rig.SetPosition("", CalmNode, 0.375) && rig.Tick(ShortFrame));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 0 && rig.CountOf(Phase::Began, "swing") == 0);
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 0 && rig.CountOf(Phase::Began, "swing") == 1);
    // 옮기지 않은 후처리는 이제 0.25초다.
    REQUIRE(rig.SetPosition("PostProcess", AddedNode, 0.375) && rig.Tick(0.25));
    CHECK(rig.CountOf(Phase::Began, "hold") == 1);
    AnimationGraphTrace trace(rig.fixture.allocator);
    REQUIRE(rig.Traces(Role::PostProcess, trace));
    double added = -1.0;
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        if (trace.nodes[playback.node].node == AddedNode) {
            added = playback.position;
        }
    }

    CHECK(added == 0.625);
}

TEST(SkeletalMeshAnimationDebug_PositionErrors) {
    DebugRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.PositionError("", CalmNode, 0.5) == ErrorCode::NotReady);
    REQUIRE(rig.UseGraph(rig.NewGraph(EventfulMain())) && rig.Tick(ShortFrame));
    CHECK(rig.PositionError("", CalmNode, platform::PlatformMath::Infinity<double>()) ==
          ErrorCode::InvalidArgument);
    // 섞는 노드와 없는 노드다.
    CHECK(rig.PositionError("", 1, 0.5) == ErrorCode::NotFound);
    CHECK(rig.PositionError("", 1000, 0.5) == ErrorCode::NotFound);
    CHECK(rig.PositionError("Other", CalmNode, 0.5) == ErrorCode::NotFound);
    CHECK(rig.PositionError("PostProcess", AddedNode, 0.5) == ErrorCode::NotReady);
    ContentHash other;
    other.bytes[0] = 1;
    CHECK(rig.PositionError("", CalmNode, 0.5, other) == ErrorCode::NotReady);
}

#endif

} // namespace skeletal_mesh_animation_debug_tests_file
} // namespace rocks::test
