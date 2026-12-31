#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"

#include <Animation/Tests/ClipTestSupport.h>
#include <Animation/Tests/EventSettingsTestSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/RequiredBonesInput.h>
#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/Test.h>

// 클립 여럿을 옮기는 도구의 시험이다: 파일에 남은 클립의 값(Docs/Design/PoseRetarget 6.3절, 6.6절).
namespace rocks::test {
namespace clip_retarget_batch_tests_file {

using namespace clip_retarget_test;

constexpr StringView Walk = "/Game/Anims/Walk";
constexpr StringView WalkDwarf = "/Game/Anims/Walk_Dwarf";
constexpr float PositionTolerance = 5.0e-3f;
constexpr float RotationTolerance = 1.0e-6f;
constexpr float ScaleTolerance = 2.0e-5f;

bool SameTracks(const ClipSource& left, const ClipSource& right) noexcept {
    if (left.tracks.Size() != right.tracks.Size() || left.frameCount != right.frameCount ||
        !(left.frameRate == right.frameRate)) {
        return false;
    }

    for (const ClipTrack& track : left.tracks) {
        const ClipTrack* const other = FindTrack(right, track.bone);
        if (other == nullptr || !clip_test::SameTrack(track, *other)) {
            return false;
        }
    }

    return true;
}

// 계획하고 실행한다. 줄이 모두 쓰였는지 본다.
bool RunAll(ClipRetargetProject& project, const ClipRetargetRequest& request,
            ClipRetargetPlan& plan) noexcept {
    Allocator& memory = project.scene.Memory();
    bool done = PlanClipRetarget(*project.service, request, memory, plan).IsOk() &&
                RunClipRetarget(project.Context(), plan, memory).IsOk();
    for (const ClipRetargetItem& item : plan.items) {
        done = done && item.state == ClipRetargetState::Written;
    }

    return done;
}

AnimationClip* RunOne(ClipRetargetProject& project) noexcept {
    ClipRetargetPlan plan(project.scene.Memory());
    const AssetId clips[] = {project.scene.Id("Walk")};
    const bool done = RunAll(project, project.scene.Request(clips), plan);
    project.Reopen();
    return done && project.ready ? project.Asset<AnimationClip>(WalkDwarf) : nullptr;
}

ClipCurve MakeCurve(ClipRetargetBatchScene& scene, StringView name, float value) noexcept {
    ClipCurve curve(scene.Memory());
    curve.name = scene.assets.Intern(name);
    curve.disabled = true;
    scene.ready = scene.ready && curve.curve.TryAddKey(0.0f, value).IsOk() &&
                  curve.curve.TryAddKey(0.1f, value * 2.0f).IsOk();
    return curve;
}

const ClipCurve* FindCurve(const AnimationClip& clip, Name name) noexcept {
    for (const ClipCurve& curve : clip.source.curves) {
        if (curve.name == name) {
            return &curve;
        }
    }

    return nullptr;
}

// 모든 설정을 기본값이 아닌 것으로 채운다.
void FillSettings(ClipRetargetBatchScene& scene, AnimationClip& clip) noexcept {
    ClipEvent event;
    event.time = 0.05f;
    event.duration = 0.02f;
    event.track = 1;
    event.name = scene.assets.Intern("Footstep");
    event.type = scene.assets.Intern("Sound");
    event.triggerChance = 0.5f;
    event.triggerOnDedicatedServer = false;
    event.triggerOnFollower = true;
    event.triggerWeightThreshold = 0.25f;
    event.filterType = ClipEventFilterType::Lod;
    event.filterLod = 2;
    scene.ready = scene.ready && event_settings_test::RegisterSettings(scene.assets.env.modules) &&
                  event_settings_test::AddAim(scene.assets.env.types, scene.Memory(), event,
                                              scene.assets.Intern("Door"));
    ClipSyncMarker marker;
    marker.name = scene.assets.Intern("LeftFoot");
    marker.time = 0.1f;
    marker.track = 1;
    clip.interpolation = ClipInterpolation::Step;
    clip.rateScale = 1.5f;
    clip.loop = true;
    clip.rootMotion.enable = true;
    clip.rootMotion.rootLock = RootMotionRootLock::Zero;
    clip.rootMotion.forceRootLock = true;
    clip.rootMotion.useNormalizedScale = false;
    clip.additive.type = AdditiveType::MeshSpaceRotation;
    clip.additive.basePose = AdditiveBasePose::LocalFrame;
    clip.additive.basePoseFrame = 2;
    clip.targetFrameRate.defaultRate = FrameRate::TryCreate(60, 1).Value();
    ClipAttributeTrack glow(clip.source.attributes.GetAllocator());
    glow.bone = scene.assets.Intern("root");
    glow.name = scene.assets.Intern("Glow");
    scene.ready = scene.ready && glow.times.TryPushBack(0.05f).IsOk() &&
                  glow.numbers.TryPushBack(2.0f).IsOk() &&
                  clip.source.attributes.TryPushBack(Move(glow)).IsOk() &&
                  clip.events.TryPushBack(Move(event)).IsOk() &&
                  clip.syncMarkers.TryPushBack(marker).IsOk() &&
                  clip.eventTracks.TryPushBack(scene.assets.Intern("First")).IsOk() &&
                  clip.eventTracks.TryPushBack(scene.assets.Intern("Second")).IsOk() &&
                  clip.source.curves.TryPushBack(MakeCurve(scene, "smile", 0.25f)).IsOk() &&
                  clip.targetFrameRate.overrides
                      .Insert(scene.assets.Intern("Mobile"), FrameRate::TryCreate(15, 1).Value())
                      .IsOk();
}

// 새 클립에서 달라져야 하는 필드다. 나머지는 원본과 같다.
bool IsChangedField(StringView name) noexcept {
    return name == "assetId_" || name == "skeleton" || name == "source" || name == "additive" ||
           name == "retargetSource";
}

// name 필드가 두 클립에서 같은지 본다. 모르는 필드는 거짓이다.
bool SameField(StringView name, const AnimationClip& left, const AnimationClip& right) noexcept {
    using detail::SameValue;
    if (name == "eventTracks") {
        return SameValue(left.eventTracks, right.eventTracks);
    }

    if (name == "events") {
        return clip_test::SameEvents(left.events.View(), right.events.View());
    }

    if (name == "syncMarkers") {
        return SameValue(left.syncMarkers, right.syncMarkers);
    }

    if (name == "interpolation") {
        return left.interpolation == right.interpolation;
    }

    if (name == "rateScale") {
        return SameValue(left.rateScale, right.rateScale);
    }

    if (name == "loop") {
        return left.loop == right.loop;
    }

    if (name == "rootMotion") {
        return SameValue(left.rootMotion, right.rootMotion);
    }

    if (name == "targetFrameRate") {
        return SameValue(left.targetFrameRate, right.targetFrameRate);
    }

    return name == "playback" && SameValue(left.playback, right.playback);
}

} // namespace clip_retarget_batch_tests_file

// 파일에 남은 클립은 키로 바로 계산한 것과 bit까지 같다. 작업 스레드의 수가 달라도 같다.
TEST(ClipRetargetBatch_WritesTheComputedKeys) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-keys", true);
    const StringView names[] = {"Walk", "Run", "Jump", "Idle", "Wave"};
    AssetId clips[5];
    for (usize index = 0; index < 5; ++index) {
        (void)scene.AddClip(names[index], index == 3 ? 1 : ClipRetargetBatchScene::Keys + index);
        clips[index] = scene.Id(names[index]);
    }

    scene.Write();
    REQUIRE(scene.ready);
    for (const uint32 workers : {0u, 3u}) {
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        if (workers != 0) {
            WorkerSchedulerConfig config;
            config.workerCount = workers;
            REQUIRE(project.scheduler.Start(config));
        }

        ClipRetargetPlan plan(scene.Memory());
        ClipRetargetRequest request = scene.Request(clips);
        request.keepsOnlyMovedBones = false;
        REQUIRE(RunAll(project, request, plan));
        REQUIRE(plan.items.Size() == 5);
        CHECK(project.AssetCount() == scene.entries.Size() + 5);
        project.Reopen();
        REQUIRE(project.ready);
        for (usize index = 0; index < 5; ++index) {
            const ClipRetargetItem& item = plan.items[index];
            CHECK(item.source == clips[index] && !item.isAdded && !item.overwrites);
            CHECK(item.issue == ClipRetargetIssue::None);
            CHECK(item.motion.missingCurve == scene.assets.Intern("speed_l"));
            CHECK(!item.target.IsNull() && item.target == project.IdOf(item.targetPath.View()));
            ClipRetargetScene direct(scene.assets.body);
            scene.FillKeys(names[index], direct);
            const RetargetedClip expected = direct.Retarget();
            REQUIRE(direct.ready && scene.ready);
            CHECK(SameTracks(expected.source, project.Tracks(item.targetPath.View())));
        }

        CHECK(project.ready);
    }
}

// 기준 pose에서 움직이지 않은 본을 빼는 설정이 계산까지 간다.
TEST(ClipRetargetBatch_LeavesOutTheBonesThatDoNotMove) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-moved");
    (void)scene.AddClip("Walk");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(RunOne(project) != nullptr);
    ClipRetargetScene direct(scene.assets.body);
    scene.FillKeys("Walk", direct);
    const RetargetedClip expected = direct.Retarget(true);
    REQUIRE(direct.ready && scene.ready);
    CHECK(expected.source.tracks.Size() < scene.assets.body.target.Count());
    CHECK(SameTracks(expected.source, project.Tracks(WalkDwarf)));
}

// 새 클립은 원본의 설정을 모두 갖는다. AnimationClip에 필드가 늘면 여기서 모르는 필드로 걸린다.
TEST(ClipRetargetBatch_KeepsEverySetting) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-fields");
    AnimationClip* const source = scene.AddClip("Walk");
    REQUIRE(scene.ready);
    FillSettings(scene, *source);
    source->retargetSource = Name{};
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    const AnimationClip* const made = RunOne(project);
    REQUIRE(made != nullptr);
    auto lease = scene.assets.env.types.Acquire(GeneratedType<AnimationClip>::Id());
    REQUIRE(lease);
    uint32 compared = 0;
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (!IsChangedField(name)) {
            CHECK(SameField(name, *source, *made));
            ++compared;
        }
    }

    CHECK(compared != 0);
    REQUIRE(made->events.Size() == 1);
    CHECK(event_settings_test::HasAim(made->events[0].settings, scene.assets.Intern("Door")));
    CHECK(made->skeleton.Handle() == project.Open("/Game/Bodies/DwarfSkeleton"));
    CHECK(made->additive.type == source->additive.type);
    CHECK(made->additive.basePose == source->additive.basePose);
    CHECK(made->additive.basePoseFrame == source->additive.basePoseFrame);
    CHECK(made->additive.basePoseClip.Handle().IsNull());
    CHECK(made->retargetSource.IsNone());
    CHECK(made->source.frameRate == source->source.frameRate);
    CHECK(made->source.frameCount == source->source.frameCount);
    CHECK(made->source.transformCurves.IsEmpty());
    REQUIRE(made->source.curves.Size() == 1);
    CHECK(clip_test::SameCurve(made->source.curves[0], source->source.curves[0]));
    REQUIRE(made->source.attributes.Size() == 1);
    const ClipAttributeTrack& glow = made->source.attributes[0];
    CHECK(glow.bone == source->source.attributes[0].bone &&
          glow.name == source->source.attributes[0].name);
    REQUIRE(glow.times.Size() == 1 && glow.numbers.Size() == 1);
    CHECK(glow.times[0] == 0.05f && glow.numbers[0] == 2.0f);

    // 루트를 붙잡거나 키 사이를 잇지 않는 설정은 틀 때의 일이다. 트랙은 온전하다.
    ClipRetargetScene direct(scene.assets.body);
    scene.FillKeys("Walk", direct);
    const RetargetedClip expected = direct.Retarget(true);
    REQUIRE(direct.ready && scene.ready);
    CHECK(SameTracks(expected.source, project.Tracks(WalkDwarf)));

    // 원본은 그대로다.
    const AnimationClip* const kept = project.Asset<AnimationClip>(Walk);
    REQUIRE(kept != nullptr);
    CHECK(kept->skeleton.Handle() == project.Open("/Game/Bodies/HumanSkeleton"));
}

// 켜져 있는 변환 커브는 옮기지 않고 그 수를 알린다.
TEST(ClipRetargetBatch_ReportsTheDroppedTransformCurves) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-transform");
    AnimationClip* const source = scene.AddClip("Walk");
    REQUIRE(scene.ready);
    for (const bool disabled : {false, true}) {
        ClipTransformCurve curve(scene.Memory());
        curve.name = scene.assets.Intern(disabled ? "hand_l" : "hand_r");
        curve.disabled = disabled;
        for (uint32 channel = 0; channel < ClipTransformCurveChannels; ++channel) {
            TangentCurve keys(scene.Memory());
            REQUIRE(keys.TryAddKey(0.0f, 1.0f));
            REQUIRE(curve.channels.TryPushBack(Move(keys)));
        }

        REQUIRE(source->source.transformCurves.TryPushBack(Move(curve)));
    }

    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    REQUIRE(RunAll(project, scene.Request(clips), plan));
    CHECK(plan.items[0].droppedTransformCurves == 1);
}

// 규칙을 어긴 속성은 그 클립의 실패로 알린다.
TEST(ClipRetargetBatch_ReportsBrokenAttributes) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-attributes");
    AnimationClip* const source = scene.AddClip("Walk");
    REQUIRE(scene.ready);
    // 키는 셋인데 값은 하나다.
    ClipAttributeTrack broken(scene.Memory());
    broken.bone = scene.assets.Intern("root");
    broken.name = scene.assets.Intern("Glow");
    REQUIRE(broken.times.TryPushBack(0.0f) && broken.times.TryPushBack(0.01f) &&
            broken.times.TryPushBack(0.02f) && broken.numbers.TryPushBack(1.0f));
    REQUIRE(source->source.attributes.TryPushBack(Move(broken)));
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    (void)RunAll(project, scene.Request(clips), plan);
    REQUIRE(plan.items.Size() == 1);
    CHECK(plan.items[0].diagnostic.code == AssetDiagnosticCode::InvalidClipData);
    CHECK(plan.items[0].diagnostic.asset == scene.Id("Walk"));
}

// 커브를 모두 복사하고, 이름을 바꾸는 표가 같은 이름의 원본을 이긴다.
TEST(ClipRetargetBatch_RenamesTheCurves) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-curves");
    AnimationClip* const source = scene.AddClip("Walk");
    REQUIRE(scene.ready);
    const StringView names[] = {"smile", "frown", "blink"};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(source->source.curves.TryPushBack(
            MakeCurve(scene, names[index], static_cast<float>(index + 1))));
    }

    RetargetCurveOutput& output = scene.assets.Retarget().curves;
    output.copiesSource = false;
    const auto map = [&](StringView from, StringView to) noexcept {
        RetargetCurveMap row;
        row.source = scene.assets.Intern(from);
        row.target = scene.assets.Intern(to);
        return output.maps.TryPushBack(row).IsOk();
    };
    // smile은 새 이름으로도 넘기고, frown의 자리는 blink가 차지한다. 없는 커브는 만들지 않는다.
    REQUIRE(map("smile", "grin") && map("blink", "frown") && map("nothing", "empty"));
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    const AnimationClip* const made = RunOne(project);
    REQUIRE(made != nullptr);
    CHECK(made->source.curves.Size() == 4);
    const auto holds = [&](StringView name, usize from) noexcept {
        const ClipCurve* const curve = FindCurve(*made, scene.assets.Intern(name));
        if (curve == nullptr) {
            return false;
        }

        ClipCurve expected = MakeCurve(scene, name, static_cast<float>(from + 1));
        return clip_test::SameCurve(*curve, expected);
    };
    CHECK(holds("smile", 0) && holds("grin", 0) && holds("frown", 2) && holds("blink", 2));
    CHECK(FindCurve(*made, scene.assets.Intern("empty")) == nullptr);
}

// 가산 클립의 기준 클립을 함께 옮기고, 새 클립은 새 기준 클립을 가리킨다.
TEST(ClipRetargetBatch_MovesTheBaseClipsToo) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-base");
    for (const StringView name : {"Aim", "Lean", "Self", "Plain", "Idle", "Pose"}) {
        (void)scene.AddClip(name);
    }

    scene.SetBase("Aim", "Lean");
    scene.SetBase("Lean", "Idle");
    scene.SetBase("Self", "Self");
    // 가산이 아니면 참조가 남아 있어도 쓰이지 않는다.
    scene.SetBase("Plain", "Pose");
    asset_test::Pointer<AnimationClip>(scene.assets.registry, scene.Find("Plain").asset)
        ->additive.type = AdditiveType::None;
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Aim"), scene.Id("Self"), scene.Id("Plain")};
    REQUIRE(RunAll(project, scene.Request(clips), plan));
    REQUIRE(plan.items.Size() == 5);
    const auto rowOf = [&](StringView name) noexcept -> usize {
        for (usize index = 0; index < plan.items.Size(); ++index) {
            if (plan.items[index].source == scene.Id(name)) {
                return index;
            }
        }

        return plan.items.Size();
    };
    CHECK(rowOf("Idle") < rowOf("Lean") && rowOf("Lean") < rowOf("Aim"));
    CHECK(rowOf("Pose") == plan.items.Size());
    for (const StringView name : {"Aim", "Self", "Plain"}) {
        CHECK(!plan.items[rowOf(name)].isAdded);
    }

    CHECK(plan.items[rowOf("Idle")].isAdded && plan.items[rowOf("Lean")].isAdded);
    project.Reopen();
    REQUIRE(project.ready);
    const auto baseOf = [&](StringView path) noexcept {
        const auto* const clip = project.Asset<AnimationClip>(path);
        return clip != nullptr ? clip->additive.basePoseClip.Handle() : ObjectHandle{};
    };
    CHECK(baseOf("/Game/Anims/Aim_Dwarf") == project.Open("/Game/Anims/Lean_Dwarf"));
    CHECK(baseOf("/Game/Anims/Lean_Dwarf") == project.Open("/Game/Anims/Idle_Dwarf"));
    CHECK(baseOf("/Game/Anims/Self_Dwarf") == project.Open("/Game/Anims/Self_Dwarf"));
    CHECK(baseOf("/Game/Anims/Plain_Dwarf").IsNull());
    CHECK(!project.Open("/Game/Anims/Self_Dwarf").IsNull());
}

// 대상 메시의 비율이 뼈대와 다르면 클립이 뼈대에 둔 메시의 pose를 가리킨다. 어느 이동 방식에서도
// 새 클립을 대상 메시에서 튼 pose가 계산한 pose와 같다.
TEST(ClipRetargetBatch_PlaysTheSameOnAMeshOfOtherProportions) {
    using namespace clip_retarget_batch_tests_file;
    ClipRetargetBatchScene scene("clip-batch-size");
    (void)scene.AddClip("Walk");
    REQUIRE(scene.ready);
    Skeleton& skeleton = scene.SkeletonOf(RetargetSide::Target);
    for (usize bone = 0; bone < skeleton.bones.bones.Size(); ++bone) {
        skeleton.bones.referencePose[bone].translation *= 1.25;
        // 앞의 둘(root, pelvis)은 이동하므로 Skeleton 방식을 쓸 수 없다.
        const BoneTranslationRetarget modes[] = {
            BoneTranslationRetarget::AnimationScaled, BoneTranslationRetarget::AnimationRelative,
            BoneTranslationRetarget::Skeleton, BoneTranslationRetarget::OrientAndScale,
            BoneTranslationRetarget::Animation};
        skeleton.retargetModes[bone] = modes[bone % 5];
    }

    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    CHECK(plan.addsRetargetSource && plan.retargetSource == scene.assets.Intern("Dwarf"));
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    project.Reopen();
    REQUIRE(project.ready);
    const auto* const made = project.Asset<AnimationClip>(WalkDwarf);
    const auto* const saved = project.Asset<Skeleton>("/Game/Bodies/DwarfSkeleton");
    const auto* const mesh = project.Asset<SkeletalMesh>("/Game/Bodies/Dwarf");
    REQUIRE(made != nullptr && saved != nullptr && mesh != nullptr);
    CHECK(made->retargetSource == scene.assets.Intern("Dwarf"));
    REQUIRE(saved->retargetSources.Size() == 1);
    CHECK(saved->retargetSources[0].name == made->retargetSource);

    ClipRetargetScene direct(scene.assets.body);
    scene.FillKeys("Walk", direct);
    const RetargetedClip expected = direct.Retarget();
    const ClipSource tracks = project.Tracks(WalkDwarf);
    REQUIRE(direct.ready && project.ready);
    PoseSkeletonReport skeletonReport(scene.Memory());
    PoseSkeleton bones(scene.Memory());
    REQUIRE(BuildPoseSkeleton(*mesh, *saved, bones, skeletonReport));
    ClipBuildInput input;
    input.source = &tracks;
    input.skeleton = saved;
    input.targetRate = tracks.frameRate;
    ClipPlayback playback(scene.Memory());
    ClipBuildReport report(scene.Memory());
    ClipBinding binding(scene.Memory());
    ClipBindingReport bindingReport(scene.Memory());
    REQUIRE(BuildClipPlayback(input, playback, report));
    REQUIRE(
        BuildClipBinding(bones, *saved, playback, made->retargetSource, binding, bindingReport));
    CHECK(bindingReport.warnings.IsEmpty());
    RequiredBones required(scene.Memory());
    Array<uint16> every(scene.Memory());
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        REQUIRE(every.TryPushBack(static_cast<uint16>(bone)));
    }

    RequiredBonesInput needed;
    needed.lodRequiredBones = every.View();
    REQUIRE(BuildRequiredBones(bones, needed, required));
    Array<Transform3f> local(scene.Memory());
    Array<Transform3f> scratch(scene.Memory());
    REQUIRE(local.TryResize(bones.BoneCount()) && scratch.TryResize(bones.BoneCount()));
    for (uint32 key = 0; key < ClipRetargetBatchScene::Keys; ++key) {
        ClipPoseContext context;
        context.seconds = key * tracks.frameRate.AsInterval();
        EvaluateClipPose(bones, binding, playback, required, context, local.View(), scratch.View());
        const Array<Transform3f> wanted = direct.TargetLocal(expected, key);
        for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
            CHECK((local[bone].translation - wanted[bone].translation).GetAbs().MaxComponent() <=
                  PositionTolerance);
            CHECK(math::Abs(Dot(local[bone].rotation, wanted[bone].rotation)) >=
                  1.0f - RotationTolerance);
            CHECK((local[bone].scale - wanted[bone].scale).GetAbs().MaxComponent() <=
                  ScaleTolerance);
        }
    }

    // 다시 옮기면 있는 pose를 쓴다.
    ClipRetargetRequest again = scene.Request(clips);
    again.suffix = "_Again";
    ClipRetargetPlan second(scene.Memory());
    REQUIRE(RunAll(project, again, second));
    CHECK(!second.addsRetargetSource && second.retargetSource == scene.assets.Intern("Dwarf"));
    project.Reopen();
    const auto* const reused = project.Asset<Skeleton>("/Game/Bodies/DwarfSkeleton");
    REQUIRE(reused != nullptr);
    CHECK(reused->retargetSources.Size() == 1);
}

} // namespace rocks::test
