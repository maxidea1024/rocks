#pragma once

#include "AnimationGraphLayerRig.h"

#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>

#include <Base/InitializerList.h>

// 컴포넌트의 후처리 그래프 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 19.9절). World에
// 에셋 loader가 없으므로 자료는 ApplyLoadedPostProcessGraph로 넣는다.
namespace rocks::test::graph_component_fixture {

inline constexpr AssetId PostAsset{Guid{0x4752415048000000ull, 21}};
inline constexpr AssetId OtherPostAsset{Guid{0x4752415048000000ull, 22}};

inline constexpr StringView PostStrength = "PostProcess/Strength";
inline constexpr StringView PostStyle = "PostProcess/Style";
inline constexpr StringView PostMachine = "PostProcess/Main";
// 후처리가 받은 pose의 arm에 더하는 이동이다.
inline constexpr float PostArm = 8.0f;
inline constexpr float OtherPostArm = 16.0f;

struct PostSpec {
    // 입력 pose의 수다. 하나여야 돈다.
    uint32 inputs = 1;
    // 입력 pose 다음에 Slot 노드가 있다.
    bool hasSlot = false;
    // 더하는 클립에 0.25초의 nudge와 0.5–0.75초의 hold가 있다.
    bool withEvents = false;
    // 더하는 것을 Flag로 고른다. 거짓이면 PostArm, 참이면 OtherPostArm이고 관성으로 바꾼다.
    bool switches = false;
    // Go를 요청하면 PostArm에서 OtherPostArm으로 바꾸는 상태 기계 Main이 더하는 것을 정한다.
    bool hasStates = false;
    // 더하는 것이 레이어 Style이고, 기본 그래프가 arm을 더한다.
    bool hasLayer = false;
    // 더하는 이동이다. switches, hasStates, hasLayer면 처음에 더하는 것이다.
    float arm = PostArm;
    AssetId skeleton = SkeletonAsset;
};

struct PostRig : LayerRig {
    explicit PostRig(WorldKind kind = WorldKind::Game) noexcept : LayerRig(kind) {
    }

    // 입력 pose에 Strength(기본값 1)만큼 arm 이동을 더하는 그래프다. 실패하면 시험이 실패하고
    // null이다.
    MutableGraph NewPost(const PostSpec& spec = {}, AssetId asset = PostAsset) noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.asset = asset;
        graph.skeleton = spec.skeleton;
        TableBuilder t(fixture.allocator);
        const AnimationValueRef strength = Parameter(t, N("Strength"), AnimationValueType::Float);
        t.tables.parameters.Last().defaultValue.x = 1.0f;
        const AnimationValueRef flag = Parameter(t, N("Flag"), AnimationValueType::Bool);
        const SharedAnimationClip added = NewClip(spec.arm);
        if (spec.withEvents) {
            AddGraphEvent(added, "nudge", 0.25f);
            AddGraphEvent(added, "hold", 0.5f, 0.25f);
        }

        for (const SharedAnimationClip& clip : {NewClip(0.0f), added, NewClip(OtherPostArm)}) {
            const auto index = static_cast<uint32>(graph.clips.Size());
            CHECK(graph.clips.TryPushBack(clip) &&
                  t.tables.references.TryPushBack(
                      AnimationReference{AnimationReferenceKind::Clip, ReferenceId(index)}));
        }

        // 0–5번은 늘 같은 자리고, 그 노드들이 읽는 것은 6번부터다.
        constexpr uint32 FirstExtra = 6;
        const bool wrapsInput = spec.hasSlot || spec.inputs == 2;
        const uint32 extraOfAdded =
            FirstExtra + (spec.hasSlot ? 1 : 0) + (spec.inputs == 2 ? 2 : 0);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {strength});
        if (spec.hasSlot) {
            (void)t.Pose(AnimationSlotNodeKey, {FirstExtra});
            t.Properties<AnimationSlotNodeProperties>([](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("slot", "DefaultSlot").IsOk();
            });
        } else if (spec.inputs == 2) {
            (void)t.Pose(AnimationTwoWayBlendNodeKey, {FirstExtra, FirstExtra + 1},
                         {t.Constant(0.5f)});
        } else if (spec.inputs == 1) {
            AddInput(t, "Pose");
        } else {
            AddClipNode(t, 0);
        }

        (void)t.Pose(AnimationMakeAdditiveNodeKey, {4, 5}, {}, {},
                     AnimationPoseSpace::LocalAdditive);
        AddClipNode(t, 0);
        if (spec.switches) {
            // 고르기의 첫 입력은 Flag가 참일 때다.
            AddSwitchNode(t, extraOfAdded + 1, extraOfAdded, flag);
        } else if (spec.hasStates) {
            AddStates(t, extraOfAdded);
        } else if (spec.hasLayer) {
            const MutableGraph style = NewArm(spec.arm, IdleAsset);
            CHECK(
                style &&
                graph.graphs.TryPushBack(SharedPtr<const AnimationGraphData>(style, style.Get())) &&
                t.tables.references.TryPushBack(
                    AnimationReference{AnimationReferenceKind::Graph, IdleAsset.value}));
            (void)t.Pose(AnimationLayerNodeKey, {});
            t.Properties<AnimationLayerProperties>([](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", "Style") &&
                       writer.WriteGuid("graph", IdleAsset.value);
            });
        } else {
            AddClipNode(t, 1);
        }

        if (wrapsInput) {
            AddInput(t, "Pose");
            if (spec.inputs == 2) {
                AddInput(t, "Other");
            }
        }

        if (spec.switches || spec.hasStates) {
            AddClipNode(t, 1);
            AddClipNode(t, 2);
        }

        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), assets.names, fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return Move(made.Value());
    }

    // --- 컴포넌트 ---

    // null이면 메시의 것을 쓴다.
    bool SetPost(AssetId asset) noexcept {
        const auto reference = GraphReference(asset);
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetPostProcessGraph(reference).IsOk() && c.GetPostProcessGraph() == reference;
        });
    }

    ErrorCode ApplyPostError(const GraphData& graph) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedPostProcessGraph(graph->asset, graph));
            return true;
        });
        return error;
    }

    bool ApplyPost(const GraphData& graph) noexcept {
        return graph && ApplyPostError(graph) == ErrorCode::None;
    }

    // 컴포넌트의 참조를 넣고 로드한 자료까지 넣는다.
    bool UsePost(const GraphData& graph) noexcept {
        return graph && SetPost(graph->asset) && ApplyPost(graph);
    }

    bool UsePost(const PostSpec& spec = {}) noexcept {
        return UsePost(NewPost(spec));
    }

    // 후처리 그래프가 post인 메시의 새 사본을 넣는다. mesh가 다르면 참조부터 바꾼다.
    bool UseMeshPost(AssetId post, int32 maxLod = -1, uint32 lodCount = 1,
                     AssetId mesh = HeroAsset) noexcept {
        const auto made = assets.ReadWithLods(fixture.allocator, lodCount, 0, SkeletonAsset);
        if (!made) {
            return false;
        }

        // 아직 다른 곳에서 읽지 않는 사본이다.
        auto& edited = const_cast<SkinnedMeshShared&>(*made);
        edited.postProcessGraph = post;
        edited.postProcessMaxLod = maxLod;
        return SetMesh(mesh) && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedSkinnedMesh(mesh, made).IsOk();
               });
    }

    bool EnablePost(bool value) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPostProcessEnabled(value);
            return c.IsPostProcessEnabled() == value;
        });
    }

    bool SetPostMaxLod(int32 lod) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetPostProcessMaxLod(lod).IsOk() && c.PostProcessMaxLod() == lod;
        });
    }

    // lod로 정하고 갱신 두 번을 한다. 첫 번째가 LOD를 정한다.
    bool TickAtLod(int32 lod, double seconds) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
                   return c.SetForcedLodModel(lod + 1).IsOk();
               }) &&
               Tick(0.0) && Tick(seconds) &&
               With([&](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == lod; });
    }

    bool IsPostPlaying() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept { return c.IsPostProcessPlaying(); });
    }

    const AnimationGraphShared* LoadedPost() noexcept {
        const AnimationGraphShared* loaded = nullptr;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            loaded = c.LoadedPostProcessGraph();
            return true;
        });
        return loaded;
    }

private:
    static void AddInput(TableBuilder& t, StringView name) noexcept {
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", name).IsOk();
        });
    }

    // Go를 요청하면 Rest에서 Turn으로 바로 간다. 두 상태의 자세는 first와 그다음 노드다.
    static void AddStates(TableBuilder& t, uint32 first) noexcept {
        MachineBuilder machine(t);
        const uint32 rest = machine.State("Rest");
        const uint32 turn = machine.State("Turn");
        const uint32 command = t.Command(AnimationTransitionRequestedNodeKey, {});
        t.CommandProperties<AnimationTransitionRequestedProperties>(
            [](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", "Go").IsOk();
            });
        TransitionOptions options;
        options.seconds = 0.0f;
        options.started = "turned";
        (void)machine.Go(rest, turn, MakeCondition(t, TableBuilder::Result(command), {command}),
                         options);
        const uint32 inputs[] = {first, first + 1};
        (void)machine.Add(rest, inputs);
    }
};

} // namespace rocks::test::graph_component_fixture
