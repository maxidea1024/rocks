#include "AnimationPostProcessRig.h"

#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationPoseNodeTable.h>
#include <Collision/CollisionQuery.h>
#include <World/Physics/ActorCollisionQuery.h>

// 메시의 두 그래프가 평가할 때 충돌을 묻는 상대를 받는다(Docs/Design/ControlRig 17.1절).
namespace rocks::test {
namespace skeletal_mesh_graph_collision_tests_file {

using namespace graph_component_fixture;

constexpr float AskedArm = 25.0f;

// 받은 자세를 그대로 내면서 충돌을 묻는다.
class AskNode {
public:
    // 답이 맞은 평가와 물음의 수다. 틀리면 -1000부터다.
    static inline int32 evaluations = 0;
    static inline int32 queries = 0;
    // 메시의 주인이다. 물음이 이 Actor에는 닿지 않아야 한다.
    static inline ObjectHandle owner;

    static void Clear() noexcept {
        evaluations = 0;
        queries = 0;
    }

    Result<void> Update(AnimationUpdateContext& context) noexcept {
        context.UpdatePose(0, 1.0f);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context) noexcept {
        const AnimationGraphEvaluation& options = context.Options();
        (options.isQuery ? queries : evaluations) += AnswersRight(options.collision) ? 1 : -1000;
        auto output = context.TakeInput(0);
        return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
    }

private:
    // 이 World에는 물리 장면도 충돌 profile도 없다.
    static bool AnswersRight(const CollisionQuery* query) noexcept {
        CollisionTrace trace;
        trace.start = Vec3d(0.0, 0.0, 100.0);
        CollisionTraceHit hit;
        if (query == nullptr || owner.IsNull() ||
            static_cast<const ActorCollisionQuery*>(query)->IgnoredActor() != owner ||
            query->Trace(trace, hit) != CollisionTraceResult::Clear) {
            return false;
        }

        trace.filter = CollisionTraceFilter::Profile;
        trace.profile = "Missing";
        return query->Trace(trace, hit) == CollisionTraceResult::InvalidFilter;
    }
};

constexpr StringView AskKey = "Test.AskCollision";
constexpr AnimationNodePin AskPins[] = {
    AnimationInputPin("Source", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

// 노드의 목록은 그것을 쓰는 그래프보다 오래 산다.
struct AskNodes {
    AskNodes() noexcept : nodes(allocator) {
        isReady =
            RegisterBuiltInAnimationNodes(nodes).IsOk() &&
            nodes
                .Register(animation_nodes::PoseNode<AskNode>(AskKey, "Ask Collision", "Test",
                                                             AskPins, AnimationPoseRule::Pose),
                          ModuleLease())
                .IsOk();
        AskNode::Clear();
    }

    SystemAllocator allocator;
    AnimationNodeRegistry nodes;
    bool isReady = false;
};

// 출력, 묻는 노드, 그 입력이다. 후처리면 입력이 받은 자세고, 아니면 arm을 AskedArm에 두는 클립이다.
MutableGraph MakeAskingGraph(PostRig& rig, const AskNodes& nodes, bool isPostProcess) noexcept {
    Allocator& allocator = rig.fixture.allocator;
    auto made = MutableGraph::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    AnimationGraphShared& graph = *made.Value();
    graph.asset = isPostProcess ? PostAsset : GraphAsset;
    graph.skeleton = SkeletonAsset;
    TableBuilder t(allocator);
    (void)t.Pose(AnimationOutputNodeKey, {1});
    (void)t.Pose(AskKey, {2});
    if (isPostProcess) {
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", "Pose").IsOk();
        });
    } else {
        CHECK(graph.clips.TryPushBack(rig.NewClip(AskedArm)) &&
              t.tables.references.TryPushBack(
                  AnimationReference{AnimationReferenceKind::Clip, PostRig::ReferenceId(0)}));
        rig.AddClipNode(t, 0);
    }

    auto program = LinkAnimationProgram(t.tables, nodes.nodes, rig.assets.names, allocator);
    CHECK(program);
    if (!program) {
        return {};
    }

    graph.program = Move(program.Value());
    return Move(made.Value());
}

TEST(SkeletalMeshGraphCollision_BothGraphsCanAsk) {
    for (const bool isPostProcess : {false, true}) {
        AskNodes nodes;
        PostRig rig;
        REQUIRE((nodes.isReady && rig.ready));
        const MutableGraph graph = MakeAskingGraph(rig, nodes, isPostProcess);
        REQUIRE((graph && (isPostProcess ? rig.UsePost(graph) : rig.UseGraph(graph))));
        AskNode::Clear();
        (void)rig.With([](SkeletalMeshComponent& c) noexcept {
            AskNode::owner = c.GetOwner();
            return true;
        });
        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.IsArm(isPostProcess ? ReferenceArm : AskedArm));
        CHECK(AskNode::evaluations > 0);
        const int32 evaluations = AskNode::evaluations;
        const int32 queries = AskNode::queries;
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            constexpr uint16 Bones[] = {Arm};
            Transform3f at[1];
            return c.EvaluateAnimationBones(Bones, at).IsOk();
        }));
        CHECK((AskNode::evaluations == evaluations && AskNode::queries == queries + 1));
    }
}

} // namespace skeletal_mesh_graph_collision_tests_file
} // namespace rocks::test
