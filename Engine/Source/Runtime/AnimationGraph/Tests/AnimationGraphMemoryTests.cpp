#include "AnimationGraphPlayTestScene.h"

#include <AnimationGraph/AnimationBindContext.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <Core/Math/MathUtility.h>

// 버퍼, 할당 실패, 노드 상태의 수명이다(Docs/Design/AnimationGraph 14.4·14.7·14.11절).
namespace animation_graph_memory_tests {

using namespace animation_graph_play_test;

// --- 무작위 그래프 ---

// 받는 노드를 먼저 더하고 입력의 번호를 나중에 만들 노드로 미리 정한다. 저장한 pose는 뒤의 것만
// 읽으므로 돌지 않는다.
struct RandomGraph {
    static constexpr uint32 SavedPoses = 3;
    static constexpr uint32 WeightCount = 4;
    static constexpr uint32 ClipCount = 3;
    static constexpr uint32 BranchNodes = 12;

    explicit RandomGraph(PlayScene& target, uint64 seed) noexcept
        : scene(target), random(seed),
          uses{Array<uint32>(target.Memory()), Array<uint32>(target.Memory()),
               Array<uint32>(target.Memory())} {
        for (uint32 index = 0; index < WeightCount; ++index) {
            constexpr StringView Names[] = {"W0", "W1", "W2", "W3"};
            weights[index] = scene.Float(Names[index], 0.5f);
        }

        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        AddBranch(0);
        for (uint32 save = 0; save < SavedPoses; ++save) {
            if (uses[save].IsEmpty()) {
                continue;
            }

            const uint32 node = Next();
            for (const uint32 use : uses[save]) {
                scene.t.tables.poseInputs[scene.t.tables.poses[use].poses.first] = node;
            }

            (void)scene.SavePose(node + 1);
            AddBranch(save + 1);
        }
    }

    // 가중을 무작위로 바꾼다. 0과 1이 자주 나온다.
    void ChangeWeights() noexcept {
        for (const AnimationValueRef weight : weights) {
            const float value = static_cast<float>(random.NextInt32InRange(-2, 6)) / 4.0f;
            scene.Set(weight, value);
        }
    }

private:
    uint32 Next() const noexcept {
        return static_cast<uint32>(scene.t.tables.poses.Size());
    }

    // 다음 번호부터 가지 하나를 더한다. 저장한 pose는 firstSave부터 읽는다.
    void AddBranch(uint32 firstSave) noexcept {
        const uint32 first = Next();
        // 번호를 정했지만 아직 만들지 않은 노드까지 센 끝이다.
        uint32 end = first + 1;
        while (Next() < end) {
            const bool mayGrow = end - first < BranchNodes;
            switch (random.NextUInt32Below(mayGrow ? 7u : 3u)) {
            case 0:
                (void)scene.PlayClip(random.NextUInt32Below(ClipCount));
                break;
            case 1:
                (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
                break;
            case 2:
                AddUse(firstSave);
                break;
            case 3:
                (void)scene.t.Pose(AnimationMultiBlendNodeKey, {end, end + 1, end + 2},
                                   {Weight(), Weight(), Weight()});
                scene.Properties<AnimationMultiBlendProperties>(
                    [](NodePropertyWriter& writer) noexcept {
                        return writer.WriteInteger("inputCount", 3);
                    });
                end += 3;
                break;
            case 4:
                (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {end, end + 1}, {Weight()});
                // 두 번째 입력은 가산이어야 하므로 순서를 맞춰 바로 만들 수 있을 때만 쓴다.
                if (Next() != end) {
                    ReplaceWithBlend();
                    end += 2;
                    break;
                }

                (void)scene.PlayClip(random.NextUInt32Below(ClipCount));
                (void)scene.t.Pose(AnimationMakeAdditiveNodeKey, {end + 2, end + 3}, {}, {},
                                   AnimationPoseSpace::LocalAdditive);
                end += 4;
                break;
            default:
                (void)scene.Blend(end, end + 1, Weight());
                scene.Properties<AnimationTwoWayBlendProperties>(
                    [&](NodePropertyWriter& writer) noexcept {
                        return writer.WriteBool("resetOnActivate", random.NextBool()) &&
                               writer.WriteBool("alwaysUpdate", random.NextBool());
                    });
                end += 2;
                break;
            }
        }
    }

    // 마지막 노드의 종류만 둘 섞기로 바꾼다. 핀의 모양이 같다.
    void ReplaceWithBlend() noexcept {
        scene.t.tables.poses.Last().nodeType = scene.t.NodeType(AnimationTwoWayBlendNodeKey);
    }

    void AddUse(uint32 firstSave) noexcept {
        if (firstSave == SavedPoses) {
            (void)scene.PlayClip(0);
            return;
        }

        const uint32 save = firstSave + random.NextUInt32Below(SavedPoses - firstSave);
        CHECK(uses[save].TryPushBack(Next()));
        // 저장 노드의 번호는 만든 뒤에 채운다.
        (void)scene.UsePose(0);
    }

    AnimationValueRef Weight() noexcept {
        return weights[random.NextUInt32Below(WeightCount)];
    }

    PlayScene& scene;
    RandomStream random;
    AnimationValueRef weights[WeightCount];
    // 저장한 pose마다 읽는 노드의 번호다.
    Array<uint32> uses[SavedPoses];
};

bool IsFinitePose(const PlayScene& scene) noexcept {
    for (const uint16 bone : scene.clips.required.Evaluate()) {
        const Transform3f& local = scene.pose.Local()[bone];
        if (!math::IsFinite(local.translation.x) || !math::IsFinite(local.rotation.w) ||
            !math::IsFinite(local.scale.x)) {
            return false;
        }
    }

    return true;
}

TEST(AnimationGraphMemory_RandomGraphsReturnTheirBuffers) {
    constexpr uint64 Graphs = 60;
    constexpr uint32 Updates = 40;
    for (uint64 seed = 1; seed <= Graphs; ++seed) {
        PlayScene scene;
        REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.AddHold(3.0f) &&
                scene.AddSlide(-4.0f, 4.0f) && scene.clips.AddCurve(0, "Smile", 0.0f, 1.0f));
        RandomGraph graph(scene, seed);
        REQUIRE(scene.Start());
        for (uint32 update = 0; update < Updates; ++update) {
            graph.ChangeWeights();
            REQUIRE(scene.Update(0.03) && scene.Evaluate());
            const float x = scene.X();
            CHECK(IsFinitePose(scene) && scene.BuffersAreFree());
            // 다시 평가하면 결과가 같고 버퍼가 늘지 않는다.
            const uint32 buffers = scene.graph->Buffers().Count();
            REQUIRE(scene.Evaluate());
            CHECK(scene.X() == x && scene.graph->Buffers().Count() == buffers);
            CHECK(scene.BuffersAreFree());
        }
    }
}

// --- 할당 실패 ---

// 버퍼를 여럿 쓰고 이벤트를 내는 그래프다.
struct FailureScene : PlayScene {
    FailureScene() noexcept : failing(clips.allocator) {
        REQUIRE(ready && AddSlide(0.0f, 8.0f) && AddHold(3.0f) &&
                clips.AddCurve(0, "Smile", 1.0f, 1.0f) && clips.AddEvent(0, 0.0f, 1.0f));
        const AnimationValueRef half = t.Constant(0.5f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationMultiBlendNodeKey, {2, 3}, {half, half});
        (void)UsePose(5);
        (void)Blend(4, 6, half);
        (void)UsePose(5);
        (void)SavePose(7);
        (void)PlayClip(1);
        (void)PlayClip(0);
        // 표를 먼저 만들어 두고 시험하는 할당만 실패시킨다.
        auto made = Bind(Memory());
        started = made.IsOk() && pose.Reset(clips.bones);
        CHECK(started);
        if (made) {
            binding = Move(made.Value());
        }
    }

    NFailAllocator failing;
    bool started = false;
};

// 준비하는 할당의 수보다 넉넉하다.
inline constexpr uint64 MaxAttempts = 4096;

TEST(AnimationGraphMemory_MakingFailsAtEveryAllocation) {
    FailureScene scene;
    REQUIRE(scene.started);
    uint64 bindFailures = 0;
    uint64 createFailures = 0;
    bool bound = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !bound; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        const auto made = scene.Bind(scene.failing);
        bound = made.IsOk();
        bindFailures += bound ? 0 : 1;
        CHECK(bound || made.Error() == ErrorCode::OutOfMemory);
    }

    bool created = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !created; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        AnimationGraphInstance instance(scene.failing);
        const auto made = instance.Initialize(scene.binding);
        created = made.IsOk();
        createFailures += created ? 0 : 1;
        CHECK(created || made.Error() == ErrorCode::OutOfMemory);
    }

    scene.failing.DisableFailure();
    CHECK(bound && created && bindFailures > 0 && createFailures > 0);
}

TEST(AnimationGraphMemory_FailedUpdateKeepsThePlaybackRunning) {
    FailureScene scene;
    REQUIRE(scene.started);
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !updated; ++attempt) {
        // 자리가 없는 새 인스턴스로 되풀이한다.
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Update(step);
        scene.failing.DisableFailure();
        updated = result.IsOk();
        if (updated) {
            break;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        const auto evaluated =
            instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        CHECK(!evaluated && evaluated.Error() == ErrorCode::NotReady);
        CHECK(instance.Events().IsEmpty() && !instance.RootMotion());
        REQUIRE(instance.Update(step) && instance.Events().Size() == 1);
        REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        CHECK(IsFinitePose(scene));
    }

    CHECK(updated && failures > 0);
}

TEST(AnimationGraphMemory_StopsAllocatingAfterAWhile) {
    FailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    const auto runs = [&]() noexcept {
        return instance.Update(step) &&
               instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    // 버퍼가 돌아가며 쓰이므로 몇 번 되풀이해야 모든 버퍼가 커브의 자리를 갖는다.
    for (uint32 warm = 0; warm < 8; ++warm) {
        REQUIRE(runs());
    }

    scene.failing.FailFromAttempt(1);
    CHECK(runs() && instance.Events().Size() == 1 && scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
}

TEST(AnimationGraphMemory_FailedEvaluationChangesNothing) {
    FailureScene scene;
    REQUIRE(scene.started);
    bool evaluated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !evaluated; ++attempt) {
        // 버퍼가 없는 새 인스턴스로 되풀이한다.
        AnimationGraphInstance instance(scene.failing);
        scene.failing.DisableFailure();
        REQUIRE(instance.Initialize(scene.binding));
        AnimationGraphStep step;
        step.deltaSeconds = 0.25;
        REQUIRE(instance.Update(step));
        const Transform3f untouched(Quat::Identity(), Vec3(123.0f, 0.0f, 0.0f), Vec3::One());
        for (Transform3f& local : scene.pose.Local()) {
            local = untouched;
        }

        scene.poseChannels.curves.Clear();
        REQUIRE(scene.poseChannels.curves.TrySet(scene.N("Old"), 7.0f));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        scene.failing.DisableFailure();
        evaluated = result.IsOk();
        const AnimationPoseBufferPool& buffers = instance.Buffers();
        CHECK(buffers.FreeCount() == buffers.Count());
        if (evaluated) {
            CHECK(scene.poseChannels.curves.Contains(scene.N("Smile")) && IsFinitePose(scene));
            break;
        }

        ++failures;
        CHECK(result.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.X() == 123.0f && scene.poseChannels.curves.Get(scene.N("Old")) == 7.0f &&
              scene.poseChannels.curves.Size() == 1);
        // 갱신 없이 다시 평가하면 된다.
        CHECK(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        CHECK(IsFinitePose(scene) && buffers.FreeCount() == buffers.Count());
    }

    CHECK(evaluated && failures > 0);
}

// --- 노드의 수명 ---

struct LifeCounts {
    int32 shared = 0;
    int32 states = 0;
    int32 resets = 0;
    int32 updates = 0;
    // 만든 노드가 이 수에 이르면 실패한다. 음수면 실패하지 않는다.
    int32 failSharedAt = -1;
    int32 failStateAt = -1;
};

LifeCounts lifeCounts;

struct CountedShared {
    explicit CountedShared(Allocator& allocator) noexcept : memory(allocator) {
        ++lifeCounts.shared;
    }

    CountedShared(const CountedShared&) = delete;
    CountedShared& operator=(const CountedShared&) = delete;

    ~CountedShared() noexcept {
        --lifeCounts.shared;
    }

    Result<void> Bind(AnimationBindContext&, const AnimationSavedPoseProperties&) noexcept {
        return lifeCounts.shared == lifeCounts.failSharedAt
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : memory.TryResize(8);
    }

    Array<uint32> memory;
};

// 게임이 만든 노드처럼 상태와 공유 자료를 갖고 입력을 그대로 넘긴다.
class CountedNode {
public:
    using Settings = AnimationSavedPoseProperties;
    using Shared = CountedShared;

    explicit CountedNode(Allocator& allocator) noexcept : memory_(allocator) {
        ++lifeCounts.states;
    }

    CountedNode(const CountedNode&) = delete;
    CountedNode& operator=(const CountedNode&) = delete;

    ~CountedNode() noexcept {
        --lifeCounts.states;
    }

    Result<void> Create(const AnimationGraphBinding&, const Settings&, const Shared&) noexcept {
        return lifeCounts.states == lifeCounts.failStateAt
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : memory_.TryResize(8);
    }

    void Reset() noexcept {
        ++lifeCounts.resets;
    }

    Result<void> Update(AnimationUpdateContext& context, const Settings&, const Shared&) noexcept {
        ++lifeCounts.updates;
        context.UpdatePose(0, 1.0f);
        return Result<void>::Success();
    }

    Result<void> Evaluate(AnimationEvaluateContext& context, const Settings&,
                          const Shared&) noexcept {
        auto output = context.TakeInput(0);
        return output ? Result<void>::Success() : Result<void>::Failure(output.Error());
    }

private:
    Array<uint32> memory_;
};

Result<void> ReadNothing(AnimationSettingsReader&, AnimationSavedPoseProperties&) noexcept {
    return Result<void>::Success();
}

constexpr AnimationNodePin CountedPins[] = {
    AnimationInputPin("Input", AnimationPinType::Pose),
    AnimationOutputPin("Pose", AnimationPinType::Pose),
};

inline constexpr StringView CountedNodeKey = "Test.Counted";

// 셈을 처음으로 돌리고 노드를 등록한다.
struct CountedScene : PlayScene {
    CountedScene() noexcept {
        lifeCounts = LifeCounts();
        AnimationNodeType type;
        type.key = CountedNodeKey;
        type.kind = AnimationNodeKind::Pose;
        type.pins = CountedPins;
        type.poseRule = AnimationPoseRule::SameAsInputs;
        type.pose = AnimationPoseFunctionsOf<CountedNode>();
        type.properties = &GeneratedType<AnimationSavedPoseProperties>::Schema;
        type.settingsSize = sizeof(AnimationSavedPoseProperties);
        type.settingsAlign = alignof(AnimationSavedPoseProperties);
        type.readSettings = &ReadAnimationSettings<AnimationSavedPoseProperties, &ReadNothing>;
        type.displayName = "Counted";
        REQUIRE(ready && AddHold(3.0f) && nodes.Register(type, ModuleLease()));
    }
};

// 출력 <- 셋 <- 클립이다.
struct LifeScene : CountedScene {
    static constexpr int32 Nodes = 3;

    LifeScene() noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        for (uint32 node = 1; node <= Nodes; ++node) {
            (void)t.Pose(CountedNodeKey, {node + 1});
        }

        (void)PlayClip(0);
    }
};

TEST(AnimationGraphMemory_NodesAreDestroyedOnce) {
    {
        LifeScene scene;
        REQUIRE(scene.Start());
        CHECK(lifeCounts.shared == LifeScene::Nodes && lifeCounts.states == LifeScene::Nodes);
        CHECK(lifeCounts.resets == LifeScene::Nodes);
        CHECK(scene.Slide(0.1) == 3.0f);
        scene.graph->Reset();
        CHECK(lifeCounts.resets == 2 * LifeScene::Nodes);
        // 연결 하나를 두 인스턴스가 함께 쓴다.
        AnimationGraphInstance other(scene.Memory());
        REQUIRE(other.Initialize(scene.binding));
        CHECK(lifeCounts.shared == LifeScene::Nodes && lifeCounts.states == 2 * LifeScene::Nodes);
    }

    CHECK(lifeCounts.shared == 0 && lifeCounts.states == 0);
}

TEST(AnimationGraphMemory_HiddenNodesAreNotUpdated) {
    CountedScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.t.Pose(CountedNodeKey, {4});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(scene.Slide(0.1) == 3.0f && lifeCounts.updates == 0);
    scene.Set(weight, 0.5f);
    CHECK(Near(scene.Slide(0.1), 3.0f, PlayTolerance) && lifeCounts.updates == 1);
    scene.Set(weight, 0.0f);
    CHECK(scene.Slide(0.1) == 3.0f && lifeCounts.updates == 1);
}

TEST(AnimationGraphMemory_OnlyMadeNodesAreDestroyed) {
    for (int32 failAt = 1; failAt <= LifeScene::Nodes; ++failAt) {
        LifeScene scene;
        lifeCounts.failSharedAt = failAt;
        CHECK(!scene.Bind(scene.Memory()));
        CHECK(lifeCounts.shared == 0);
        lifeCounts.failSharedAt = -1;
        auto binding = scene.Bind(scene.Memory());
        REQUIRE(binding);
        lifeCounts.failStateAt = failAt;
        {
            AnimationGraphInstance instance(scene.Memory());
            CHECK(!instance.Initialize(binding.Value()));
        }

        CHECK(lifeCounts.states == 0 && lifeCounts.shared == LifeScene::Nodes);
    }

    CHECK(lifeCounts.shared == 0);
}

} // namespace animation_graph_memory_tests
