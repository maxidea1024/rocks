#include "AnimationGraphLogTestSupport.h"
#include "AnimationGraphNodeRig.h"
#include "AnimationGraphStateRig.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프가 다른 그래프를 부른다(Docs/Design/AnimationGraph 19.6절): 안쪽의
// 이벤트, 상태의 경로, 슬롯, 관성, 경고.
namespace rocks::test {
namespace skeletal_mesh_animation_graph_call_tests_file {

using namespace graph_component_fixture;

constexpr StringView CallName = "Upper";
constexpr StringView UpperMachine = "Upper/Main";
constexpr float PlayedArm = 60.0f;

// 안쪽 그래프는 다른 시험의 것을 그대로 쓴다.
template <typename Rig>
struct Calling : Rig {
    // inner를 Upper라는 이름으로 부르고 그 결과를 그대로 내는 그래프다. flags마다 같은 이름의 Bool
    // 파라미터를 두고 안쪽에 넘긴다. input이 비어 있지 않으면 거기에 기준 자세를 준다.
    MutableGraph NewCaller(const MutableGraph& inner, std::initializer_list<StringView> flags = {},
                           StringView input = {}) noexcept {
        auto made = MutableGraph::TryMake(this->fixture.allocator, this->fixture.allocator);
        if (!made || !inner) {
            CHECK(false);
            return {};
        }

        inner->asset = OtherGraphAsset;
        AnimationGraphShared& graph = *made.Value();
        graph.asset = GraphAsset;
        graph.skeleton = SkeletonAsset;
        CHECK(graph.graphs.TryPushBack(SharedPtr<const AnimationGraphData>(inner, inner.Get())));
        TableBuilder t(this->fixture.allocator);
        CHECK(t.tables.references.TryPushBack(
            AnimationReference{AnimationReferenceKind::Graph, OtherGraphAsset.value}));
        Array<Array<uint8>> records(this->fixture.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationCallGraphNodeKey, {});
        AnimationProgramPose& call = t.tables.poses.Last();
        for (const StringView flag : flags) {
            const AnimationValueRef value =
                this->Parameter(t, this->N(flag), AnimationValueType::Bool);
            CHECK(t.tables.valueInputs.TryPushBack(value));
            ++call.inputs.count;
            CHECK(records.TryPushBack(
                t.Record<AnimationCallParameter>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", flag) &&
                           writer.WriteEnum("type", AnimationValueType::Bool);
                })));
        }

        if (!input.IsEmpty()) {
            CHECK(t.tables.poseInputs.TryPushBack(2u));
            ++call.poses.count;
        }

        t.Properties<AnimationCallGraphProperties>([&](NodePropertyWriter& writer) noexcept {
            const StringView inputs[] = {input};
            return writer.WriteText("name", CallName) &&
                   writer.WriteGuid("graph", OtherGraphAsset.value) &&
                   writer.WriteTextArray("inputs",
                                         Span<const StringView>(inputs, input.IsEmpty() ? 0 : 1)) &&
                   writer.WriteRecordArray("parameters",
                                           GeneratedType<AnimationCallParameter>::Schema(),
                                           records.View());
        });
        if (!input.IsEmpty()) {
            (void)t.Pose(AnimationReferencePoseNodeKey, {});
        }

        auto program = LinkAnimationProgram(t.tables, EngineAnimationNodes(), this->assets.names,
                                            this->fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return Move(made.Value());
    }

    // 입력 pose를 그대로 내는 그래프다.
    MutableGraph NewPass(StringView input) noexcept {
        auto made = MutableGraph::TryMake(this->fixture.allocator, this->fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        made.Value()->skeleton = SkeletonAsset;
        TableBuilder t(this->fixture.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", input).IsOk();
        });
        auto program = LinkAnimationProgram(t.tables, EngineAnimationNodes(), this->assets.names,
                                            this->fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        made.Value()->program = Move(program.Value());
        return Move(made.Value());
    }
};

TEST(SkeletalMeshGraphCall_Events) {
    Calling<GraphRig> rig;
    GraphSpec spec;
    spec.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(rig.NewGraph(spec))) && rig.Tick(0.625));
    CHECK(rig.IsArm(CalmArm));
    CHECK(rig.recorder.Are({Fired({}, Phase::Triggered, rig.N("step")),
                            Fired({}, Phase::Began, rig.N("swing")),
                            Fired({}, Phase::Ticked, rig.N("swing"))}));
    // 그래프를 멈추면 안쪽에서 시작한 구간도 끝난다.
    REQUIRE(rig.SetGraph(AssetId{}) && rig.Tick(ShortFrame));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 1);
}

// 안쪽 상태 기계는 부르는 노드의 이름을 앞에 붙인 경로로 찾는다.
TEST(SkeletalMeshGraphCall_States) {
    Calling<StateRig> rig;
    REQUIRE(rig.ready && rig.Listen() &&
            rig.UseGraph(rig.NewCaller(rig.NewStateGraph(), {"Run", "Rest"})));
    const Name machine = rig.N(UpperMachine);
    const Name fast = rig.N("Fast");
    CHECK(rig.KnowsNothingOf(MainMachine) && !rig.KnowsNothingOf(UpperMachine));
    REQUIRE(rig.Tick(ShortFrame) && rig.Set("Run", true) && rig.Tick(ShortFrame) &&
            rig.Tick(ShortFrame));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Optional<Name> state = c.CurrentAnimationState(machine);
        const Optional<float> weight = c.AnimationStateWeight(machine, fast);
        return state && *state == fast && weight && *weight > 0.0f && *weight < 1.0f;
    }));
    REQUIRE(rig.changes.Size() == 2);
    CHECK(rig.changes[0].machine == machine && rig.changes[1].machine == machine &&
          rig.changes[1].next == fast);
    CHECK(rig.CountOf(Phase::Triggered, "go") == 1);
}

// 전이 요청은 그래프를 가리지 않는다.
TEST(SkeletalMeshGraphCall_TransitionRequests) {
    Calling<StateRig> rig;
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(rig.NewStateGraph(spec))) &&
            rig.Tick(ShortFrame) && rig.IsArm(CalmArm));
    REQUIRE(rig.Request("Go") && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
}

TEST(SkeletalMeshGraphCall_Slot) {
    GraphLogCapture capture;
    Calling<GraphRig> rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewCaller(rig.NewGraph())) &&
            rig.Apply(Attack, rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm)));
    REQUIRE(rig.Tick(HalfBlend) && rig.IsArm(CalmArm));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    CHECK(rig.IsArm(PlayedArm));
    CHECK(capture.Pumped().noSlotNode == 0 && capture.Pumped().noSlotLayer == 0);
}

// 받는 노드가 어느 그래프에도 없으면 안쪽의 요청도 컴포넌트가 맡는다.
TEST(SkeletalMeshGraphCall_Inertia) {
    for (const bool inertializes : {false, true}) {
        Calling<GraphRig> rig;
        GraphSpec spec;
        spec.switches = true;
        spec.inertializes = inertializes;
        REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(rig.NewGraph(spec), {"Flag"})) &&
                rig.Tick(HalfBlend) && rig.Tick(HalfBlend) && rig.IsArm(CalmArm));
        REQUIRE(rig.Set("Flag", true) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(Blended(CalmArm, FastestArm)));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(FastestArm));
    }
}

// 부르는 그래프 없이 재생하면 입력 pose는 기준 자세다. 시작할 때 한 번 알린다.
TEST(SkeletalMeshGraphCall_InputPoseWarning) {
    GraphLogCapture capture;
    Calling<GraphRig> rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewPass("Base")));
    REQUIRE(rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(ReferenceArm));
    CHECK(capture.Pumped().inputPoses == 1);
    REQUIRE(rig.UseGraph(rig.NewCaller(rig.NewPass("Base"), {}, "Base"), OtherGraphAsset) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(ReferenceArm));
    CHECK(capture.Pumped().inputPoses == 1 && capture.Pumped().notPlayed == 0);
}

// 안쪽 그래프가 찾지 못한 이름과 맞지 않는 마커도 알린다.
TEST(SkeletalMeshGraphCall_InnerWarnings) {
    {
        GraphLogCapture capture;
        Calling<GraphRig> rig;
        GraphSpec spec;
        spec.slot = "Nowhere";
        REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewCaller(rig.NewGraph(spec))) &&
                rig.Tick(ShortFrame));
        CHECK(capture.Pumped().missingName == 1);
    }

    GraphLogCapture capture;
    Calling<NodeRig> rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewCaller(rig.NewSyncGraph(true))) &&
            rig.Tick(ShortFrame));
    CHECK(capture.Pumped().syncMismatch == 1 && capture.Pumped().syncMismatchInCall == 1);
}

} // namespace skeletal_mesh_animation_graph_call_tests_file
} // namespace rocks::test
