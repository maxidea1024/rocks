#pragma once

#include "AnimationBlendComponentRig.h"
#include "AnimationGraphLogTestSupport.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInertializeNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationGraph/Tests/AnimationGraphTestScene.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/AnimationGraphShared.h>

#include <Base/InitializerList.h>

// 컴포넌트가 애니메이션 그래프를 재생하는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph
// 15.12절). 그래프는 표를 손으로 채운 프로그램으로 만들고 ApplyLoadedAnimationGraph로 넣는다.
namespace rocks::test::graph_component_fixture {

using namespace blend_component_fixture;
using animation_graph_test::TableBuilder;
using nodegraph::NodePropertyWriter;
using MutableGraph = SharedPtr<AnimationGraphShared>;
using GraphData = SharedPtr<const AnimationGraphShared>;
using Phase = ClipEventPhase;

inline constexpr AssetId GraphAsset{Guid{0x4752415048000000ull, 1}};
inline constexpr AssetId OtherGraphAsset{Guid{0x4752415048000000ull, 2}};
inline constexpr AssetId ForeignSkeleton{Guid{0x4752415048000000ull, 3}};
inline constexpr float GraphTolerance = 1.0e-3f;
inline constexpr float GraphClipLength = 1.0f;
// 그래프의 두 클립이 두는 arm 이동이다. Speed가 0이면 앞의 것, 1이면 뒤의 것이다.
inline constexpr float CalmArm = 20.0f;
inline constexpr float FastestArm = 40.0f;
// moves인 앞 클립의 root가 +X로 움직이는 속도(cm/s)다.
inline constexpr float GraphRootSpeed = 64.0f;
// 파라미터의 기본값이다.
inline constexpr int32 DefaultCount = 3;
// switches인 그래프가 관성으로 바꾸는 시간(초)이다.
inline constexpr float SwitchSeconds = 0.25f;

// 만들 그래프다. 출력 <- (Inertialize) <- (Slot) <- 섞기나 고르기 <- 클립 둘이다. 파라미터는
// Speed(Float), Flag(Bool), Count(Int), Direction(Vec2), Aim(Vec3), Style(Name)이다.
struct GraphSpec {
    // 비어 있으면 Slot 노드가 없다.
    StringView slot = "DefaultSlot";
    // 참이면 Speed로 섞는 대신 Flag로 고른다. Flag가 거짓이면 앞 클립이다. 관성으로 바꾼다.
    bool switches = false;
    // 앞 클립에 0.25초의 step과 0.5–0.75초의 swing이 있다.
    bool withEvents = false;
    // 앞 클립의 root가 움직인다.
    bool moves = false;
    // 참이면 Speed를 Int로 선언하고 쓰지 않는다(에셋의 새 판이 타입을 바꾼 경우).
    bool speedIsInt = false;
    // Speed의 기본값이다. speedIsInt면 쓰지 않는다.
    float defaultSpeed = 0.0f;
    // 앞 클립 대신 BlendRig::NewBlend의 블렌드를 Speed로 재생한다.
    bool usesBlend = false;
    // 출력 바로 앞에 Inertialize 노드가 있다. 없으면 컴포넌트가 관성을 맡는다.
    bool inertializes = false;
    AssetId skeleton = SkeletonAsset;
};

struct GraphRig : BlendRig {
    explicit GraphRig(WorldKind kind = WorldKind::Game) noexcept : BlendRig(kind) {
    }

    // --- 자료 ---

    // arm을 내내 arm에 두는 1초짜리 클립이다. speed가 0이 아니면 root가 그 속도로 움직인다.
    SharedAnimationClip NewClip(float arm, float speed = 0.0f) noexcept {
        SharedAnimationClip clip = NewCompositionClip(fixture.allocator);
        if (!clip.data) {
            return clip;
        }

        AnimationClipData& data = EditClip(clip);
        data.skeleton = SkeletonAsset;
        data.playLength = GraphClipLength;
        data.playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        data.playback.sampleCount = 2;
        bool filled =
            data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View()).IsOk();
        const float offsets[] = {0.0f, arm};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3::One()) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        if (speed != 0.0f) {
            data.rootMotion.enable = true;
            filled = filled && data.playback.tracks[Root].translation.TryPushBack(
                                   Vec3(speed * GraphClipLength, 0.0f, 0.0f));
        }

        CHECK(filled);
        return clip;
    }

    void AddGraphEvent(const SharedAnimationClip& clip, StringView name, float time,
                       float duration = 0.0f) noexcept {
        ClipEvent event;
        event.name = N(name);
        event.time = time;
        event.duration = duration;
        CHECK(EditClip(clip).events.TryPushBack(Move(event)));
    }

    static AnimationValueRef Parameter(TableBuilder& t, Name name,
                                       AnimationValueType type) noexcept {
        AnimationProgramParameter parameter;
        parameter.name = name;
        parameter.type = type;
        CHECK(t.tables.parameters.TryPushBack(parameter));
        return AnimationValueRef::Make(AnimationValueTable::Parameter,
                                       static_cast<uint32>(t.tables.parameters.Size() - 1));
    }

    static Guid ReferenceId(uint32 index) noexcept {
        constexpr uint64 High = 0x47524150485245ull;
        return Guid{High, index + 1ull};
    }

    void AddClipNode(TableBuilder& t, uint32 clip) noexcept {
        (void)t.Pose(AnimationClipNodeKey, {}, {t.Constant(1.0f), t.Constant(0.0f)});
        t.Properties<AnimationClipNodeProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("clip", ReferenceId(clip)).IsOk();
        });
    }

    void AddSwitchNode(TableBuilder& t, uint32 a, uint32 b, AnimationValueRef condition) noexcept {
        (void)t.Pose(AnimationSelectByBoolNodeKey, {a, b},
                     {condition, t.Constant(SwitchSeconds), t.Constant(SwitchSeconds)});
        const Array<uint8> blend =
            t.Record<AnimationSelectBlend>([](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("transition", AnimationSelectTransition::Inertial).IsOk();
            });
        t.Properties<AnimationSelectByBoolProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
                .IsOk();
        });
    }

    // 실패하면 시험이 실패하고 null이다.
    MutableGraph NewGraph(const GraphSpec& spec = {}) noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.skeleton = spec.skeleton;
        TableBuilder t(fixture.allocator);
        const AnimationValueRef speed = Parameter(
            t, N("Speed"), spec.speedIsInt ? AnimationValueType::Int : AnimationValueType::Float);
        if (!spec.speedIsInt) {
            t.tables.parameters.Last().defaultValue.x = spec.defaultSpeed;
        }

        const AnimationValueRef flag = Parameter(t, N("Flag"), AnimationValueType::Bool);
        (void)Parameter(t, N("Count"), AnimationValueType::Int);
        t.tables.parameters.Last().defaultValue.intValue = DefaultCount;
        (void)Parameter(t, N("Direction"), AnimationValueType::Vec2);
        (void)Parameter(t, N("Aim"), AnimationValueType::Vec3);
        (void)Parameter(t, N("Style"), AnimationValueType::Name);
        t.tables.parameters.Last().defaultValue.name = N("Calm");

        // 늘 바로 다음 번호의 노드를 읽는다.
        uint32 next = 1;
        (void)t.Pose(AnimationOutputNodeKey, {next});
        if (spec.inertializes) {
            (void)t.Pose(AnimationInertializeNodeKey, {++next});
            t.Properties<AnimationInertializeNodeProperties>(
                [](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("boneProfile", {}).IsOk();
                });
        }

        if (!spec.slot.IsEmpty()) {
            (void)t.Pose(AnimationSlotNodeKey, {++next});
            t.Properties<AnimationSlotNodeProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteText("slot", spec.slot).IsOk();
            });
        }

        const SharedAnimationClip calm = NewClip(CalmArm, spec.moves ? GraphRootSpeed : 0.0f);
        if (spec.withEvents) {
            AddGraphEvent(calm, "step", 0.25f);
            AddGraphEvent(calm, "swing", 0.5f, 0.25f);
        }

        if (spec.usesBlend) {
            const MutableBlend blend = NewBlend();
            CHECK(blend && AddClipEvent(blend, 0, "left", 0.25f));
            CHECK(
                graph.blends.TryPushBack(SharedPtr<const AnimationBlendData>(blend, blend.Get())));
            CHECK(t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Blend, ReferenceId(0)}));
            // X, Y, 배율, 시작 위치다.
            (void)t.Pose(AnimationBlendNodeKey, {},
                         {speed, t.Constant(0.0f), t.Constant(1.0f), t.Constant(0.0f)});
            t.Properties<AnimationBlendNodeProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteGuid("blend", ReferenceId(0)).IsOk();
            });
        } else {
            for (const SharedAnimationClip& clip : {calm, NewClip(FastestArm)}) {
                const auto index = static_cast<uint32>(graph.clips.Size());
                CHECK(graph.clips.TryPushBack(clip));
                CHECK(t.tables.references.TryPushBack(
                    AnimationReference{AnimationReferenceKind::Clip, ReferenceId(index)}));
            }

            if (spec.switches) {
                // 고르기의 첫 입력은 Flag가 참일 때다.
                AddSwitchNode(t, next + 2, next + 1, flag);
            } else {
                (void)t.Pose(AnimationTwoWayBlendNodeKey, {next + 1, next + 2},
                             {spec.speedIsInt ? t.Constant(0.0f) : speed});
            }

            AddClipNode(t, 0);
            AddClipNode(t, 1);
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

    SoftObjectRef<AnimationGraph> GraphReference(AssetId asset) noexcept {
        SoftObjectRef<AnimationGraph> reference(fixture.allocator);
        CHECK(asset.IsNull() || reference.TryAssign(asset, {}));
        return reference;
    }

    bool SetGraph(AssetId asset = GraphAsset) noexcept {
        const auto reference = GraphReference(asset);
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationGraph(reference).IsOk();
        });
    }

    ErrorCode ApplyGraphError(const GraphData& graph, AssetId asset = GraphAsset) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedAnimationGraph(asset, graph));
            return true;
        });
        return error;
    }

    // 참조를 넣고 로드한 자료까지 넣는다.
    bool UseGraph(const GraphData& graph, AssetId asset = GraphAsset) noexcept {
        return graph && SetGraph(asset) && ApplyGraphError(graph, asset) == ErrorCode::None;
    }

    bool UseGraph(const GraphSpec& spec = {}) noexcept {
        return UseGraph(NewGraph(spec));
    }

    template <class T>
    ErrorCode SetError(StringView name, T value) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        const Name parameter = name.IsEmpty() ? Name{} : N(name);
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetAnimationParameter(parameter, value));
            return true;
        });
        return error;
    }

    template <class T>
    bool Set(StringView name, T value) noexcept {
        return SetError(name, value) == ErrorCode::None;
    }

    bool HasFloat(StringView name, float value) noexcept {
        const Name parameter = N(name);
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Optional<float> found = c.AnimationParameterFloat(parameter);
            return found && *found == value;
        });
    }

    bool SetInitialSpeed(float value) noexcept {
        AnimationGraphParameterValue speed;
        speed.name = N("Speed");
        speed.value.x = value;
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetInitialAnimationParameters({&speed, 1}).IsOk();
        });
    }

    bool SetPlayMode(AnimationMode mode) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationMode(mode);
            return c.AnimationMode() == mode;
        });
    }

    bool Enable(bool value) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetEnableAnimation(value);
            return true;
        });
    }

    bool IsGraphPlaying() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept { return c.IsAnimationGraphPlaying(); });
    }

    const AnimationGraphShared* Loaded() noexcept {
        const AnimationGraphShared* loaded = nullptr;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            loaded = c.LoadedAnimationGraph();
            return true;
        });
        return loaded;
    }

    // root는 움직이지 않고 arm만 옮긴 pose인지다.
    bool IsArm(float arm) noexcept {
        return IsPose(0.0f, arm);
    }

    // 그래프나 단일 재생의 이벤트를 하나씩 받을 때마다 act를 부른다. act는 rig보다 오래 산다.
    template <typename Act>
    bool OnEvent(Act& act) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.clipEvent
                .TryAddLambda(
                    [&act, &c](WeakObjectRef<SkeletalMeshComponent>,
                               const SkeletalMeshClipEvent& event) noexcept { act(c, event); })
                .IsOk();
        });
    }
};

} // namespace rocks::test::graph_component_fixture
