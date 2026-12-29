#pragma once

#include "../../AnimationRuntime/Tests/BlendPlayerTestSupport.h"
#include "AnimationGraphTestScene.h"

#include <Animation/BoneBlendProfile.h>
#include <Animation/ClipPlaybackAttribute.h>
#include <AnimationGraph/AnimationEvaluateContext.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/AnimationNodeAsset.h>
#include <AnimationGraph/AnimationUpdateContext.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationWeightInput.generated.h>
#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <AnimationRuntime/PoseBlend.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/SharedAnimationClipEvaluation.h>
#include <Core/Math/RandomStream.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <TestSupport/MathTestSupport.h>

// 손으로 만든 클립과 프로그램으로 그래프를 재생하는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 14.13절).
namespace animation_graph_play_test {

using namespace animation_graph_test;
using nodegraph::NodePropertyWriter;
using rocks::test::Near;
using rocks::test::NFailAllocator;
using rocks::test::blend_player_fixture::BlendPlayerScene;
using rocks::test::blend_player_fixture::Child;
using rocks::test::blend_player_fixture::Root;

inline constexpr uint16 Tip = 2;
inline constexpr uint32 PlayBoneCount = 3;
inline constexpr float PlayTolerance = 1.0e-4f;

inline Guid ClipGuid(uint32 clip) noexcept {
    return Guid{0x504c4159434c4950ull, clip + 1ull};
}

inline Guid GraphGuid(uint32 graph) noexcept {
    return Guid{0x504c415947525048ull, graph + 1ull};
}

inline Guid NodeAssetGuid(uint32 asset) noexcept {
    return Guid{0x504c41594e4f4445ull, asset + 1ull};
}

inline constexpr Guid BlendGuid{0x504c4159424c4e44ull, 1};
inline constexpr Guid CurveGuid{0x504c415943555256ull, 1};

// 값을 돌려주는 도우미가 REQUIRE 대신 쓴다. 거짓이면 시험이 실패한다.
inline bool Must(bool succeeded) noexcept {
    CHECK(succeeded);
    return succeeded;
}

// 클립 재생 노드의 설정이다.
struct PlayOptions {
    bool loop = true;
    bool resetOnRelevant = false;
    AnimationPoseSpace space = AnimationPoseSpace::Pose;
    AnimationSyncMethod syncMethod = AnimationSyncMethod::None;
    StringView syncGroup;
};

// 불린 그래프 하나의 표다.
struct CalledGraphTables {
    explicit CalledGraphTables(Allocator& allocator) noexcept
        : tables(allocator), graphs(allocator) {
    }

    AnimationProgramTables tables;
    // 이 그래프가 부르는 그래프의 번호다.
    Array<uint32> graphs;
};

// 스켈레톤은 root → child → tip(기준 이동 (0, 10, 0))이다. 클립을 더하고, 표를 출력에서 아래로
// 차례로 채우고, Start를 부른 뒤 갱신과 평가를 되풀이한다.
struct PlayScene {
    PlayScene() noexcept
        : clips(PlayBoneCount), nodes(clips.allocator), t(clips.allocator), values(clips.allocator),
          curves(clips.allocator), nodeAssets(clips.allocator), boneCurves(clips.allocator),
          masks(clips.allocator), slotGroups(clips.allocator), curveNames(clips.allocator),
          called(clips.allocator), graphs(clips.allocator), calledData(clips.allocator),
          pose(clips.allocator), poseChannels(clips.allocator) {
        ready = clips.ready && RegisterBuiltInAnimationNodes(nodes).IsOk();
    }

    Allocator& Memory() noexcept {
        return clips.allocator;
    }

    Name N(StringView text) noexcept {
        return clips.N(text);
    }

    // --- 클립 ---

    // child의 이동이 1초 동안 (from, 10, 0)에서 (to, 10, 0)으로 가는 클립이다.
    bool AddSlide(float from, float to) noexcept {
        return clips.AddClip(FrameRate::TryCreate(1, 1).Value(), Child, Vec3(from, 10.0f, 0.0f),
                             Vec3(to, 10.0f, 0.0f));
    }

    // child의 이동이 늘 (x, 10, 0)인 1초 클립이다.
    bool AddHold(float x) noexcept {
        return AddSlide(x, x);
    }

    // 클립에 tip의 이동을 더한다.
    bool MoveTip(uint32 clip, float x) noexcept {
        const Vec3 at(x, 10.0f, 0.0f);
        ClipPlaybackTrack track(Memory());
        ClipPlayback& playback = clips.Clip(clip).playback;
        return track.translation.TryPushBack(at) && track.translation.TryPushBack(at) &&
               track.rotation.TryPushBack(Quat::Identity()) &&
               track.rotation.TryPushBack(Quat::Identity()) &&
               track.scale.TryPushBack(Vec3::One()) && playback.trackToBone.TryPushBack(Tip) &&
               playback.tracks.TryPushBack(Move(track));
    }

    // child만 scale배인 본별 프로필이다.
    bool AddProfile(StringView name, float scale,
                    BoneBlendProfileMode mode = BoneBlendProfileMode::TimeFactor) noexcept {
        BoneBlendProfile profile(Memory());
        profile.name = N(name);
        profile.mode = mode;
        BoneBlendScale bone;
        bone.boneName = N("child");
        bone.scale = scale;
        return profile.bones.TryPushBack(bone) &&
               clips.skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    // --- 표 ---

    AnimationValueRef Param(StringView name, AnimationValueType type, Slot value) noexcept {
        AnimationProgramParameter parameter;
        parameter.name = N(name);
        parameter.type = type;
        CHECK(t.tables.parameters.TryPushBack(parameter));
        CHECK(values.TryPushBack(value));
        return AnimationValueRef::Make(AnimationValueTable::Parameter,
                                       static_cast<uint32>(values.Size() - 1));
    }

    AnimationValueRef Float(StringView name, float value) noexcept {
        return Param(name, AnimationValueType::Float, Slot::FromFloat(value));
    }

    // 파라미터의 값을 바꾼다. 다음 갱신부터 쓴다.
    void Set(AnimationValueRef parameter, Slot value) noexcept {
        values[parameter.Index()] = value;
    }

    void Set(AnimationValueRef parameter, float value) noexcept {
        Set(parameter, Slot::FromFloat(value));
    }

    // TableBuilder의 것과 같다.
    template <typename T, typename Write>
    Array<uint8> Record(Write write) noexcept {
        return t.Record<T>(write);
    }

    template <typename T, typename Write>
    void Properties(Write write) noexcept {
        t.Properties<T>(write);
    }

    template <typename T, typename Write>
    void CommandProperties(Write write) noexcept {
        t.CommandProperties<T>(write);
    }

    uint32 PlayClip(uint32 clip, AnimationValueRef rate, AnimationValueRef start,
                    const PlayOptions& options) noexcept {
        const uint32 node = t.Pose(AnimationClipNodeKey, {}, {rate, start}, {}, options.space);
        Properties<AnimationClipNodeProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("clip", ClipGuid(clip)) &&
                   writer.WriteBool("loop", options.loop) &&
                   writer.WriteBool("resetOnRelevant", options.resetOnRelevant) &&
                   writer.WriteEnum("syncMethod", options.syncMethod) &&
                   writer.WriteText("syncGroup", options.syncGroup);
        });
        return node;
    }

    // 배율 1로 처음부터 재생한다.
    uint32 PlayClip(uint32 clip, const PlayOptions& options = {}) noexcept {
        return PlayClip(clip, t.Constant(1.0f), t.Constant(0.0f), options);
    }

    // 둘을 weight로 섞는다. 0이면 a, 1이면 b다.
    uint32 Blend(uint32 a, uint32 b, AnimationValueRef weight,
                 std::initializer_list<uint32> required = {},
                 AnimationPoseSpace space = AnimationPoseSpace::Pose) noexcept {
        return t.Pose(AnimationTwoWayBlendNodeKey, {a, b}, {weight}, required, space);
    }

    // 가중 입력의 설정을 바꾼 둘 섞기다. source가 Curve면 값 입력이 없다.
    template <typename Write>
    uint32 BlendBy(uint32 a, uint32 b, std::initializer_list<AnimationValueRef> inputs,
                   Write writeWeight) noexcept {
        const uint32 node = t.Pose(AnimationTwoWayBlendNodeKey, {a, b}, inputs);
        const Array<uint8> weight = Record<AnimationWeightInput>(writeWeight);
        Properties<AnimationTwoWayBlendProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecord("weight", GeneratedType<AnimationWeightInput>::Schema(), weight.View())
                .IsOk();
        });
        return node;
    }

    // 이름을 붙인 pose와 그것을 읽는 노드다. save는 저장 노드의 번호다.
    uint32 SavePose(uint32 input) noexcept {
        const uint32 node = t.Pose(AnimationSavePoseNodeKey, {input});
        NameLastPose();
        return node;
    }

    uint32 UsePose(uint32 save) noexcept {
        const uint32 node = t.Pose(AnimationUsePoseNodeKey, {save});
        NameLastPose();
        return node;
    }

    // 다음에 더할 pose 노드의 번호다.
    uint32 Next() const noexcept {
        return static_cast<uint32>(t.tables.poses.Size());
    }

    // --- 재생 ---

    // 표와 클립으로 연결을 만든다. 할당은 allocator에서 한다.
    Result<SharedPtr<const AnimationGraphBinding>> Bind(Allocator& allocator) noexcept {
        using Output = Result<SharedPtr<const AnimationGraphBinding>>;
        if (!data) {
            if (auto made = MakeData(); !made) {
                return Output::Failure(made.Error());
            }
        }

        return BindData(data, allocator);
    }

    // 같은 메시로 graphData를 연결한다. Bind 뒤에 부른다.
    Result<SharedPtr<const AnimationGraphBinding>>
    BindData(SharedPtr<const AnimationGraphData> graphData, Allocator& allocator) noexcept {
        AnimationGraphMesh mesh;
        mesh.bones = SharedPtr<const PoseSkeleton>(data, &clips.bones);
        mesh.skeletonBones = skeletonBones;
        mesh.skeleton = meshSkeleton;
        mesh.boneCurves = boneCurves.View();
        mesh.masks = masks.View();
        mesh.slotGroups = slotGroups.View();
        mesh.curveNames = curveNames.View();
        return BindAnimationGraph(Move(graphData), mesh, allocator);
    }

    bool Start() noexcept {
        auto made = Bind(Memory());
        CHECK(made);
        if (!made) {
            return false;
        }

        binding = Move(made.Value());
        auto instance = SharedPtr<AnimationGraphInstance>::TryMake(Memory(), Memory());
        if (!instance || !instance.Value()->Initialize(binding) || !pose.Reset(clips.bones)) {
            return false;
        }

        graph = Move(instance.Value());
        return true;
    }

    // 갱신 한 번이다. step.deltaSeconds만 정하려면 Update(seconds)를 쓴다.
    bool Update(const AnimationGraphStep& step) noexcept {
        return graph->SetParameters(values.View()).IsOk() && graph->Update(step).IsOk();
    }

    bool Update(double seconds) noexcept {
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        return Update(step);
    }

    // 이벤트를 모으며 갱신하고 모인 수를 돌려준다.
    usize UpdateEvents(double seconds) noexcept {
        AnimationGraphEventStep events{random};
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.events = &events;
        CHECK(Update(step));
        return graph->Events().Size();
    }

    // root motion을 뽑으며 갱신한다.
    Optional<Transform3f> UpdateRootMotion(double seconds) noexcept {
        AnimationGraphStep step;
        step.deltaSeconds = seconds;
        step.extractRootMotion = true;
        step.lockRoot = true;
        CHECK(Update(step));
        return graph->RootMotion();
    }

    bool Evaluate() noexcept {
        if (!graph->Evaluate(clips.required, pose, poseChannels)) {
            return false;
        }

        // 노드가 자세를 섞을 때마다 속성도 같은 가중으로 섞는지 본다.
        CHECK(!checksAttributes || FollowsPose());
        return true;
    }

    // 섞은 속성 Follow의 x다. 없으면 기본값인 0이고, 참조 pose의 x도 0이다.
    float FollowX(uint16 bone) noexcept {
        const AnimationAttributeValue* value =
            poseChannels.attributes.Find({bone, N("Follow"), AnimationAttributeType::Vector});
        return value != nullptr ? value->Get<Vec3>().x : 0.0f;
    }

    // child와 tip의 섞은 속성이 섞은 자세를 따르는지다.
    bool FollowsPose() noexcept {
        constexpr float Tolerance = 1.0e-3f;
        const auto follows = [&](const Pose& shown) noexcept {
            return Near(FollowX(Child), shown.Local()[Child].translation.x, Tolerance) &&
                   Near(FollowX(Tip), shown.Local()[Tip].translation.x, Tolerance);
        };
        if (follows(pose)) {
            return true;
        }

        // 관성은 자세에만 남는다. 속성은 관성을 뺀 자세를 따른다.
        AnimationGraphEvaluation query;
        query.isQuery = true;
        Pose plain(Memory());
        PoseChannels plainChannels(Memory());
        return plain.Reset(clips.bones) &&
               graph->Evaluate(clips.required, plain, plainChannels, query) && follows(plain);
    }

    // 갱신하고 평가한 child의 x다. 실패하면 시험도 실패한다.
    float Slide(double seconds) noexcept {
        CHECK(Update(seconds) && Evaluate());
        return X();
    }

    float X(uint16 bone = Child) const noexcept {
        return pose.Local()[bone].translation.x;
    }

    // 클립이 움직이는 child와 tip마다 이동과 값이 같은 속성 Follow를 넣는다. 속성이 이미 있는
    // 클립은 그대로 둔다. 재생을 시작할 때 저절로 부른다.
    bool AddFollow() noexcept {
        for (const SharedAnimationClip& clip : clips.data.clips) {
            ClipPlayback& playback = rocks::test::blend_player_fixture::EditClip(clip).playback;
            if (!playback.attributes.IsEmpty()) {
                continue;
            }

            for (usize index = 0; index < playback.tracks.Size(); ++index) {
                const int32 bone = playback.trackToBone[index];
                if (bone != Child && bone != Tip) {
                    continue;
                }

                ClipPlaybackAttribute attribute(Memory());
                attribute.bone = N(bone == Child ? "child" : "tip");
                attribute.name = N("Follow");
                attribute.type = AnimationAttributeType::Vector;
                float time = 0.0f;
                for (const Vec3& value : playback.tracks[index].translation) {
                    if (!attribute.times.TryPushBack(time) ||
                        !attribute.numbers.TryPushBack(value.x) ||
                        !attribute.numbers.TryPushBack(value.y) ||
                        !attribute.numbers.TryPushBack(value.z)) {
                        return false;
                    }

                    time += static_cast<float>(playback.Length());
                }

                if (!playback.attributes.TryPushBack(Move(attribute))) {
                    return false;
                }
            }
        }

        return true;
    }

    // 클립 하나를 바로 평가한 pose를 out에 쓴다.
    void EvaluateClip(uint32 clip, double seconds, Array<Transform3f>& out) noexcept {
        Array<Transform3f> component(Memory());
        Array<Transform3f> base(Memory());
        REQUIRE(out.TryResize(PlayBoneCount) && component.TryResize(PlayBoneCount) &&
                base.TryResize(PlayBoneCount));
        EvaluateSharedAnimationClip(clips.bones, clips.required, clips.data.clips.View(),
                                    binding->Clips(), clip, seconds, false, out.View(),
                                    component.View(), base.View());
    }

    // 평가한 pose가 expected를 정규화한 것과 bit까지 같다.
    bool SameNormalized(Array<Transform3f>& expected) noexcept {
        NormalizePoseRotations(clips.required.Evaluate(), expected.View());
        for (const uint16 bone : clips.required.Evaluate()) {
            const Transform3f& a = pose.Local()[bone];
            const Transform3f& b = expected[bone];
            if (!(a.translation == b.translation) || !(a.rotation == b.rotation) ||
                !(a.scale == b.scale)) {
                return false;
            }
        }

        return true;
    }

    // 모든 버퍼가 풀로 돌아왔다.
    bool BuffersAreFree() const noexcept {
        return graph->Buffers().FreeCount() == graph->Buffers().Count();
    }

    BlendPlayerScene clips;
    AnimationNodeRegistry nodes;
    TableBuilder t;
    // 파라미터마다의 지금 값이다.
    Array<Slot> values;
    // CurveGuid의 커브다. 하나까지다.
    Array<TangentCurve> curves;
    // 다른 모듈의 노드가 쓰는 실행 자료다. 주 그래프만 쓴다. id는 NodeAssetGuid(번호)다.
    Array<SharedPtr<const AnimationNodeAsset>> nodeAssets;
    Array<AnimationBoneCurve> boneCurves;
    Array<AnimationBoneMask> masks;
    // 스켈레톤의 슬롯이다.
    Array<AnimationSlotGroupMember> slotGroups;
    // 스켈레톤의 커브 이름이다.
    Array<Name> curveNames;
    // 불린 그래프다. 뒤의 것이 앞의 것을 부를 수 있다. 주 그래프는 t에 있다.
    Array<CalledGraphTables> called;
    // t의 그래프가 부르는 그래프의 번호다.
    Array<uint32> graphs;
    // called와 순서가 같은 재생 자료다. Bind가 만든다.
    Array<SharedPtr<const AnimationGraphData>> calledData;
    // 자료의 스켈레톤과 같아야 한다. 둘 다 비어 있다.
    AssetId meshSkeleton;
    SharedPtr<const SkeletonBoneTable> skeletonBones;
    SharedPtr<const AnimationGraphData> data;
    SharedPtr<const AnimationGraphBinding> binding;
    SharedPtr<AnimationGraphInstance> graph;
    Pose pose;
    PoseChannels poseChannels;
    RandomStream random{1};
    // 자세만 고치는 노드를 쓰는 시험은 끈다.
    bool checksAttributes = true;
    bool ready = false;

private:
    void NameLastPose() noexcept {
        Properties<AnimationSavedPoseProperties>(
            [](NodePropertyWriter& writer) noexcept { return writer.WriteText("name", "Shared"); });
    }

    Result<void> MakeData() noexcept {
        if (!AddFollow()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 표본이 없으면 메시도 만들지 않으므로 클립 하나를 놓는다.
        if ((clips.data.samples.IsEmpty() && !clips.AddSample(0)) || !clips.Start()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto table = SharedPtr<SkeletonBoneTable>::TryMake(Memory(), Memory());
        if (!table || !BuildSkeletonBoneTable(clips.skeleton, *table.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        skeletonBones = SharedPtr<const SkeletonBoneTable>(Move(table.Value()));
        calledData.Clear();
        for (uint32 graph = 0; graph < called.Size(); ++graph) {
            auto built =
                MakeGraphData(called[graph].tables, called[graph].graphs, graph, calledData);
            if (!built) {
                return Result<void>::Failure(built.Error());
            }

            CHECK(calledData.TryPushBack(Move(built.Value())));
        }

        for (usize curve = 0; curve < curves.Size(); ++curve) {
            CHECK(t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Curve, CurveGuid}));
        }

        for (uint32 asset = 0; asset < nodeAssets.Size(); ++asset) {
            CHECK(t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::NodeAsset, NodeAssetGuid(asset)}));
        }

        auto built = MakeGraphData(t.tables, graphs, static_cast<uint32>(called.Size()), calledData,
                                   &curves);
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        data = Move(built.Value());
        return Result<void>::Success();
    }

    // made는 앞에서 만든 불린 그래프다.
    Result<SharedPtr<const AnimationGraphData>>
    MakeGraphData(AnimationProgramTables& tables, const Array<uint32>& calls, uint32 graph,
                  const Array<SharedPtr<const AnimationGraphData>>& made,
                  Array<TangentCurve>* ownCurves = nullptr) noexcept {
        using Made = Result<SharedPtr<const AnimationGraphData>>;
        auto shared = SharedPtr<AnimationGraphData>::TryMake(Memory(), Memory());
        if (!shared) {
            return Made::Failure(shared.Error());
        }

        AnimationGraphData& value = *shared.Value();
        value.asset = AssetId{GraphGuid(graph)};
        for (uint32 clip = 0; clip < clips.data.clips.Size(); ++clip) {
            CHECK(tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Clip, ClipGuid(clip)}));
            CHECK(value.clips.TryPushBack(clips.data.clips[clip]));
        }

        CHECK(tables.references.TryPushBack(
            AnimationReference{AnimationReferenceKind::Blend, BlendGuid}));
        CHECK(value.blends.TryPushBack(
            SharedPtr<const AnimationBlendData>(skeletonBones, &clips.data)));
        if (ownCurves != nullptr) {
            value.curves = Move(*ownCurves);
            value.nodeAssets = Move(nodeAssets);
        }

        for (const uint32 call : calls) {
            CHECK(tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Graph, GraphGuid(call)}));
            CHECK(value.graphs.TryPushBack(made[call]));
        }

        auto program = LinkAnimationProgram(tables, nodes, clips.names, Memory());
        if (!program) {
            return Made::Failure(program.Error());
        }

        value.program = Move(program.Value());
        return Made::Success(SharedPtr<const AnimationGraphData>(Move(shared.Value())));
    }
};

} // namespace animation_graph_play_test
