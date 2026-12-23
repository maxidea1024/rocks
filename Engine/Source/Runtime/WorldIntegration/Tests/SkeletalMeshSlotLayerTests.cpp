#include "AnimationCompositionComponentRig.h"

#include <Animation/BranchFilter.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>

#include <Base/InitializerList.h>

// 슬롯 레이어 시험이다(Docs/Design/AnimationComposition 7.2절). 메시는 root와 arm(기준 이동 x = 10)
// 두 본이고 회전이 없어, component 공간의 arm x는 두 이동의 합이다.
namespace rocks::test {
namespace skeletal_mesh_slot_layer_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using mesh_fixture::ClipAsset;
using mesh_fixture::ErrorOf;
using mesh_fixture::HeroAsset;
using mesh_fixture::SkeletonAsset;

constexpr float Tolerance = 1.0e-4f;
constexpr uint32 Root = 0;
constexpr uint32 Arm = 1;
// 기준 pose와, 0초에 멈춘 단일 클립의 arm 이동이다.
constexpr float ReferenceArm = 10.0f;
// MakeAnimatedClip의 morph 커브 값이다.
constexpr float ClipMorph = 0.75f;
constexpr double HalfBlend = 0.125;

// 경고 수다. 슬롯과 본의 경고를 나눠 센다.
class Warnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        if (event.level == LogLevel::Warning) {
            noLayer += message.Contains("has no slot layer for it", Exact) ? 1 : 0;
            noBone += message.Contains("the branch is ignored", Exact) ? 1 : 0;
            noBase += message.Contains("its base pose is not available", Exact) ? 1 : 0;
        }

        return Result<void>::Success();
    }

    uint32 noLayer = 0;
    uint32 noBone = 0;
    uint32 noBase = 0;
};

// 시험 동안의 기록을 Warnings로 보낸다. 앞 시험이 남긴 기록은 먼저 버린다.
struct Logs {
    Logs() noexcept : drained(Drain(allocator)), system(allocator, Config()), installed(system) {
        ready = system.Start().IsOk() && system.AddSink(warnings).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope scope(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    const Warnings& Pumped() noexcept {
        (void)system.Pump();
        return warnings;
    }

    Warnings warnings;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope installed;
    bool ready = false;
};

// 가지 하나다. bone이 비어 있으면 온몸이다.
struct LayerSpec {
    StringView slot;
    StringView bone;
    int32 blendDepth = 0;
};

struct SlotRig : Rig {
    // slot 하나를 쓰는 2초짜리 컴포지션이다. pose는 내내 root x와 arm x다. morph가 0 이상이면 커브
    // m0에 그 값을 넣는다.
    MutableComposition Pose(StringView group, StringView slot, float rootX, float armX,
                            float morph = -1.0f) noexcept {
        MutableComposition made = Make(group);
        AnimationCompositionClip clip(fixture.allocator);
        AnimationClipData& data = clip.data;
        data.skeleton = SkeletonAsset;
        data.playLength = CompositionLength;
        data.playback.sampleCount = 1;
        bool filled =
            made && data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View());
        const float offsets[] = {rootX, armX};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        if (morph >= 0.0f) {
            ClipCurve curve(fixture.allocator);
            curve.name = N("m0");
            filled = filled && curve.curve.TryAddKey(0.0f, morph) &&
                     data.playback.curves.TryPushBack(Move(curve));
        }

        AnimationCompositionPlacedSegment segment;
        segment.clipEndTime = CompositionLength;
        segment.length = CompositionLength;
        AnimationCompositionTrack track(fixture.allocator);
        track.slot = N(slot);
        track.length = CompositionLength;
        filled = filled && track.segments.TryPushBack(segment) &&
                 made->clips.TryPushBack(Move(clip)) && made->tracks.TryPushBack(Move(track));
        return filled ? Move(made) : MutableComposition{};
    }

    ErrorCode LayersError(std::initializer_list<LayerSpec> specs) noexcept {
        Array<AnimationSlotLayer> layers(fixture.allocator);
        for (const LayerSpec& spec : specs) {
            AnimationSlotLayer layer(fixture.allocator);
            layer.slot = spec.slot.IsEmpty() ? Name{} : N(spec.slot);
            if (!spec.bone.IsEmpty()) {
                BranchFilter branch;
                branch.boneName = N(spec.bone);
                branch.blendDepth = spec.blendDepth;
                if (!layer.branches.TryPushBack(branch)) {
                    return ErrorCode::OutOfMemory;
                }
            }

            if (!layers.TryPushBack(Move(layer))) {
                return ErrorCode::OutOfMemory;
            }
        }

        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetSlotLayers(layers.View()));
            return true;
        });
        return error;
    }

    bool SetLayers(std::initializer_list<LayerSpec> specs) noexcept {
        return LayersError(specs) == ErrorCode::None;
    }

    // component 공간의 pose가 root 이동과 arm의 local 이동으로 만든 값인지다.
    bool IsPose(float rootX, float armX) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Span<const Transform3f> pose = c.ComponentSpaceTransforms();
            return pose.Size() == 2 && Near(pose[Root].translation.x, rootX, Tolerance) &&
                   Near(pose[Arm].translation.x, rootX + armX, Tolerance);
        });
    }

    bool IsReference() noexcept {
        return IsPose(0.0f, ReferenceArm);
    }

    bool IsMorph(float weight) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.MorphWeights().Size() == 1 && Near(c.MorphWeights()[0], weight, Tolerance);
        });
    }

    // 움직이는 단일 클립을 0초에 멈춰 둔다: arm x = 10, m0 = 0.75.
    bool HoldClip() noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"));
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        return clip && reference.TryAssign(ClipAsset, {}) &&
               With([&](SkeletalMeshComponent& c) noexcept {
                   const bool played = c.PlayAnimation(reference, false).IsOk() &&
                                       c.ApplyLoadedClip(ClipAsset, clip).IsOk();
                   c.Stop();
                   return played;
               });
    }
};

// 설정이 없으면 DefaultSlot이 온몸을 덮는다. 단일 클립이 없는 컴포넌트다.
TEST(SkeletalMeshSlotLayer_DefaultWholeBody) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.SlotLayers().IsEmpty(); }));
    REQUIRE(!rig.Play(Attack).IsNull());
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
    // 끝까지 재생하면 참조 pose로 돌아간다. 블렌드 아웃의 가운데(1.875초)도 본다.
    REQUIRE(rig.Tick(1.625));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Has(AllEnded()));
    CHECK(rig.IsReference());
}

// DefaultSlot이라는 이름이 아직 없을 때 준비한 레이어도, 이름이 생긴 뒤의 재생을 덮는다.
TEST(SkeletalMeshSlotLayer_DefaultSlotNamedLater) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Wave, rig.Pose("Face", "FaceSlot", 9.0f, 9.0f)));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsReference());
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 가지 마스크는 그 가지의 본만 바꾼다.
TEST(SkeletalMeshSlotLayer_Branches) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f));

    // 재생 중에 설정을 바꾸면 다음 평가부터 쓴다. 깊이 2에 걸쳐 늘면 root는 절반, arm은 전부다.
    REQUIRE(rig.SetLayers({{"UpperBody", "root", 2}}));
    CHECK(rig.IsPose(0.0f, 30.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 30.0f));
    REQUIRE(rig.SetLayers({{"UpperBody", {}}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 레이어는 적은 순서로 덮는다. 뒤의 온몸 레이어는 앞의 것을 가린다.
TEST(SkeletalMeshSlotLayer_Order) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 4.0f, 12.0f)) &&
            rig.Apply(Wave, rig.Pose("Upper", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"DefaultSlot", {}}, {"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && !rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(4.0f, 30.0f));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}, {"DefaultSlot", {}}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(4.0f, 12.0f));
}

// 단일 클립의 pose와 커브 위에 덮고, 끝나면 단일 클립으로 돌아간다.
TEST(SkeletalMeshSlotLayer_OverSingleClip) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(HalfBlend));
    CHECK(rig.IsReference() && rig.IsMorph(ClipMorph));
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 20.0f) && rig.IsMorph((ClipMorph + 0.25f) * 0.5f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.25f));
    REQUIRE(rig.Tick(2.0));
    CHECK(rig.IsReference() && rig.IsMorph(ClipMorph));

    // 커브가 없는 재생: 온몸 레이어는 바탕의 커브를 가중만큼 줄이고, 가지 레이어는 그대로 둔다.
    REQUIRE(rig.Apply(Wave, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.0f));
    REQUIRE(rig.SetLayers({{"DefaultSlot", "arm"}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f) && rig.IsMorph(ClipMorph));
}

// allowAnimCurveEvaluation을 끄면 컴포지션의 커브도 쓰지 않는다.
TEST(SkeletalMeshSlotLayer_CurvesDisabled) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsMorph(0.25f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAllowAnimCurveEvaluation(false);
        return true;
    }));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.0f));
}

// 단일 노드를 끝내도 진행 중인 컴포지션의 pose가 한 프레임도 끊기지 않는다.
TEST(SkeletalMeshSlotLayer_SingleNodeStops) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAnimationMode(AnimationMode::AnimationBlueprint);
        return !c.IsSingleNodeActive();
    }));
    CHECK(rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 일시정지하면 pose를 유지하고, forceRefPose면 시간만 흐른다.
TEST(SkeletalMeshSlotLayer_PauseAndForceRefPose) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(rig.Tick(HalfBlend));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return true;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        c.SetForceRefPose(true);
        return true;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsReference() && rig.IsAt(handle, "A", 0.625f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetForceRefPose(false);
        return true;
    }));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 메시 사본이 바뀌면 재생이 끝나고 마스크를 새 메시로 다시 만든다.
TEST(SkeletalMeshSlotLayer_MeshReload) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 30.0f));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.recorder.Has(AllEnded()) && rig.IsReference());
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 30.0f));
}

// 설정은 깊은 복사이고, 거부하면 그대로다.
TEST(SkeletalMeshSlotLayer_Settings) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.SetLayers({{"DefaultSlot", {}}, {"UpperBody", "arm", 3}}));
    CHECK(rig.LayersError({{"DefaultSlot", {}}, {{}, {}}}) == ErrorCode::InvalidArgument);
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationSlotLayer> layers(rig.fixture.allocator);
        AnimationSlotLayer layer(rig.fixture.allocator);
        layer.slot = rig.N("UpperBody");
        return layer.branches.TryPushBack(BranchFilter{}) && layers.TryPushBack(Move(layer)) &&
               ErrorOf(c.SetSlotLayers(layers.View())) == ErrorCode::InvalidArgument;
    }));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Span<const AnimationSlotLayer> layers = c.SlotLayers();
        return layers.Size() == 2 && layers[0].slot == rig.N("DefaultSlot") &&
               layers[0].branches.IsEmpty() && layers[1].slot == rig.N("UpperBody") &&
               layers[1].branches.Size() == 1 && layers[1].branches[0].boneName == rig.N("arm") &&
               layers[1].branches[0].blendDepth == 3;
    }));
    CHECK(rig.SetLayers({}));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.SlotLayers().IsEmpty(); }));
}

// 레이어가 없는 슬롯은 에셋마다 한 번 알리고 이벤트와 통지만 낸다. 없는 본은 마스크를 만들 때
// 알린다.
TEST(SkeletalMeshSlotLayer_Warnings) {
    Logs logs;
    SlotRig rig;
    REQUIRE(logs.ready && rig.ready);
    const MutableComposition data = rig.Pose("Body", "UpperBody", 2.0f, 30.0f);
    REQUIRE(data && rig.AddEvent(data, "Hit", 0.125f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle first = rig.Play(Attack);
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsReference());
    CHECK(rig.recorder.Has(Fired(first, ClipEventPhase::Triggered, rig.N("Hit"))));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(logs.Pumped().noLayer == 1 && logs.warnings.noBone == 0);

    // 가지가 하나도 없는 본이면 pose가 바뀌지 않는다.
    REQUIRE(rig.SetLayers({{"UpperBody", "tail"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5) && rig.Tick(0.5));
    CHECK(rig.IsReference());
    CHECK(logs.Pumped().noLayer == 1 && logs.warnings.noBone == 1);

    // 설정을 바꾸면 슬롯을 다시 본다.
    REQUIRE(rig.SetLayers({{"DefaultSlot", {}}}) && !rig.Play(Attack).IsNull());
    CHECK(logs.Pumped().noLayer == 2 && logs.warnings.noBone == 1);
}

// 기준 클립이 없는 가산 클립은 한 번 알리고 pose를 바꾸지 않는다.
TEST(SkeletalMeshSlotLayer_InvalidAdditive) {
    Logs logs;
    SlotRig rig;
    REQUIRE(logs.ready && rig.ready);
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f);
    REQUIRE(data);
    data->clips[0].data.additiveType = AdditiveType::LocalSpace;
    data->clips[0].data.additiveBasePose = AdditiveBasePose::Scaled;
    data->tracks[0].additiveType = AdditiveType::LocalSpace;
    REQUIRE(rig.Apply(Attack, data));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsReference());
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(logs.Pumped().noBase == 1 && logs.warnings.noLayer == 0);
}

} // namespace skeletal_mesh_slot_layer_tests_file
} // namespace rocks::test
