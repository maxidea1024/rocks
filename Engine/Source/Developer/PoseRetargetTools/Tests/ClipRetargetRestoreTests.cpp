#include "CancellingAllocator.h"
#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Tests/ClipTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/Test.h>

// 쓰지 못한 에셋을 되돌리는 것과, 계획의 설정이 계산까지 가는 것의
// 시험이다(Docs/Design/PoseRetarget 6.3절).
namespace rocks::test {
namespace clip_retarget_restore_tests_file {

using namespace clip_retarget_test;

constexpr uint64 CancelStride = 211;
constexpr StringView WalkDwarf = "/Game/Anims/Walk_Dwarf";
constexpr StringView DwarfSkeleton = "/Game/Bodies/DwarfSkeleton";

} // namespace clip_retarget_restore_tests_file

// 저장하지 못하면 열려 있던 클립의 값, 참조, 트랙이 앞의 것이고 편집한 것으로 남지 않는다.
TEST(ClipRetargetRestore_PutsTheOpenClipBack) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-clip");
    for (const StringView name : {"Walk", "Idle", "Walk_Dwarf", "Old"}) {
        (void)scene.AddClip(name, 2);
    }

    REQUIRE(scene.ready);
    scene.SetBase("Walk", "Idle");
    scene.SetBase("Walk_Dwarf", "Old");
    for (const StringView name : {"Walk_Dwarf", "Old"}) {
        scene.SetSkeleton(name, scene.Find("DwarfSkeleton").asset);
    }

    asset_test::Pointer<AnimationClip>(scene.assets.registry, scene.Find("Walk_Dwarf").asset)
        ->rateScale = OldRate;
    scene.Write();
    REQUIRE(scene.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    ClipRetargetRequest request = scene.Request(clips);
    request.overwrites = true;
    for (const bool wasOpen : {false, true}) {
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        EditorPackageSet& set = project.service->Packages();
        const ClipSource before = project.Tracks(WalkDwarf);
        const auto* clip = project.Asset<AnimationClip>(WalkDwarf);
        REQUIRE(clip != nullptr);
        const ObjectHandle base = clip->additive.basePoseClip.Handle();
        const ObjectHandle skeleton = clip->skeleton.Handle();
        REQUIRE(!base.IsNull() && !skeleton.IsNull());
        if (!wasOpen) {
            REQUIRE(set.CloseOpened({}));
        }

        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        project.files.faults.replace = asset_database_test::MemoryError;
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        project.files.faults = {};
        for (const ClipRetargetItem& item : plan.items) {
            CHECK(item.state == ClipRetargetState::Failed);
        }

        Array<AssetId> open(scene.Memory());
        REQUIRE(set.CollectOpen(open));
        // 열려 있던 것은 클립과 그것이 가리키던 둘이다.
        CHECK(open.Size() == (wasOpen ? 3 : 0));
        if (wasOpen) {
            CHECK(!set.Find(scene.Id("Walk_Dwarf"))->dirty);
            CHECK(clip->rateScale == OldRate);
            CHECK(clip->additive.basePoseClip.Handle() == base);
            CHECK(clip->skeleton.Handle() == skeleton);
        } else {
            clip = project.Asset<AnimationClip>(WalkDwarf);
            REQUIRE(clip != nullptr);
            CHECK(clip->rateScale == OldRate);
        }

        const ClipSource after = project.Tracks(WalkDwarf);
        REQUIRE(project.ready && after.tracks.Size() == before.tracks.Size());
        for (usize track = 0; track < before.tracks.Size(); ++track) {
            CHECK(clip_test::SameTrack(before.tracks[track], after.tracks[track]));
        }

        CHECK(project.AssetCount() == scene.entries.Size());
    }
}

// 뼈대를 저장하지 못하면 더한 pose를 뗀다.
TEST(ClipRetargetRestore_PutsTheOpenSkeletonBack) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-skeleton");
    (void)scene.AddClip("Walk", 2);
    REQUIRE(scene.ready);
    // 이동 방식이 비율을 보지 않아도 pose를 적는다. 방식은 나중에 바뀔 수 있다.
    scene.SkeletonOf(RetargetSide::Target).bones.referencePose[1].translation *= 2.0;
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const auto* const skeleton = project.Asset<Skeleton>(DwarfSkeleton);
    REQUIRE(skeleton != nullptr);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    CHECK(plan.addsRetargetSource);
    project.files.faults.replace = asset_database_test::MemoryError;
    CHECK(!RunClipRetarget(project.Context(), plan, scene.Memory()));
    project.files.faults = {};
    CHECK(skeleton->retargetSources.IsEmpty());
    CHECK(!project.service->Packages().Find(scene.Id("DwarfSkeleton"))->dirty);
    CHECK(project.AssetCount() == scene.entries.Size());

    // 고친 뒤에는 된다.
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(skeleton->retargetSources.Size() == 1);
}

// 쓸 자리가 막혔으면 뼈대도 바꾸지 않는다.
TEST(ClipRetargetRestore_LeavesTheSkeletonWhenNothingIsWritten) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-taken");
    (void)scene.AddClip("Walk", 2);
    REQUIRE(scene.ready);
    scene.SkeletonOf(RetargetSide::Target).bones.referencePose[1].translation *= 2.0;
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    auto path = scene.layout.ParsePath(WalkDwarf);
    REQUIRE(path);
    REQUIRE(project.service->Packages().Create(path.Value(), GeneratedType<AnimationClip>::Id(),
                                               asset_test::FixedId(0x77)));
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(plan.items[0].issue == ClipRetargetIssue::PathTaken);
    const auto* const skeleton = project.Asset<Skeleton>(DwarfSkeleton);
    REQUIRE(skeleton != nullptr);
    CHECK(skeleton->retargetSources.IsEmpty());
}

// 메시 짝에서 쓰지 못하는 사슬은 계획이 알려 준다. 클립은 그대로 만든다.
TEST(ClipRetargetRestore_PlansTellTheUnusableChains) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-chain");
    (void)scene.AddClip("Walk", 2);
    REQUIRE(scene.ready);
    // 대상의 몸에는 왼팔의 사슬이 끝나는 본이 없다.
    const Name hand = scene.assets.Intern("hand_l");
    const auto rename = [&](BoneHierarchy& bones) noexcept {
        for (BoneInfo& bone : bones.bones) {
            bone.name = bone.name == hand ? scene.assets.Intern("paw_l") : bone.name;
        }
    };
    rename(scene.Mesh(RetargetSide::Target).bones);
    rename(scene.SkeletonOf(RetargetSide::Target).bones);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Walk")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    const auto tellsHand = [&]() noexcept {
        usize count = 0;
        for (const RetargetBindIssue& issue : plan.bindIssues) {
            count +=
                issue.kind == RetargetBindIssue::Kind::MissingBone && issue.name == hand ? 1 : 0;
        }

        return count == 1;
    };
    CHECK(tellsHand());
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(tellsHand() && plan.items[0].state == ClipRetargetState::Written);
}

// 고른 프로필, 기본 프로필, 게임 값이 계산까지 간다.
TEST(ClipRetargetRestore_UsesTheProfilesAndTheGameValues) {
    using namespace clip_retarget_restore_tests_file;
    using pose_retarget_fixture::TestLiftStepDefinition;
    ClipRetargetBatchScene scene("clip-restore-profile");
    (void)scene.AddClip("Walk", 2);
    auto* const lift = scene.assets.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready && lift != nullptr);
    lift->name = scene.assets.Intern("Lift");
    lift->bone = scene.assets.Intern("head");
    lift->height = 0.0f;
    const uint32 usual = scene.assets.AddProfile("Usual");
    scene.assets.Profile(usual).isActiveByDefault = true;
    scene.assets.Override(usual, "Lift", "", "height", "10");
    const uint32 raised = scene.assets.AddProfile("Raised");
    scene.assets.Drive(raised, "Lift", "", "height", "", "raise");
    const Name raise = scene.assets.AddGameValue("raise", RetargetGameValueKind::Number);
    REQUIRE(scene.assets.ready);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    const Name head = scene.assets.Intern("head");
    const Name profiles[] = {scene.assets.Intern("Raised")};
    const RetargetGameValue values[] = {RetargetGameValue::Number(raise, 25.0)};
    ClipRetargetRequest request = scene.Request(clips);
    request.overwrites = true;
    request.keepsOnlyMovedBones = false;
    Name missing;
    const auto headAfter = [&]() noexcept {
        ClipRetargetPlan plan(scene.Memory());
        const bool done =
            PlanClipRetarget(*project.service, request, scene.Memory(), plan).IsOk() &&
            RunClipRetarget(project.Context(), plan, scene.Memory()).IsOk() &&
            plan.items[0].state == ClipRetargetState::Written;
        project.Reopen();
        const ClipSource tracks = project.Tracks(WalkDwarf);
        const ClipTrack* const track = done ? FindTrack(tracks, head) : nullptr;
        CHECK(track != nullptr);
        missing = done ? plan.items[0].motion.missingGameValue : Name{};
        return track != nullptr ? track->translation[0] : Vec3::Zero();
    };
    const Vec3 lifted = headAfter();
    request.usesDefaultProfiles = false;
    const Vec3 plain = headAfter();
    request.profiles = profiles;
    const Vec3 waiting = headAfter();
    CHECK(missing == raise);
    request.gameValues = values;
    const Vec3 driven = headAfter();
    CHECK(missing.IsNone());
    REQUIRE(project.ready);
    constexpr float Tolerance = 1.0e-2f;
    CHECK(math::Abs((lifted - plain).Length() - 10.0f) <= Tolerance);
    CHECK((waiting - plain).Length() <= Tolerance);
    CHECK(math::Abs((driven - plain).Length() - 25.0f) <= Tolerance);
}

// 편집기의 집합은 엔진 폴더에 새 클립을 만들지 않는다. 엔진을 고치는 도구도 게임의 뼈대를 쓰는
// 클립은 저장하지 못한다.
TEST(ClipRetargetRestore_ProtectsTheEngineFolder) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-engine");
    (void)scene.AddClip("Walk", 2);
    scene.Write();
    REQUIRE(scene.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    ClipRetargetRequest request = scene.Request(clips);
    request.folder = "/Engine/Anims";
    for (const bool isProtected : {true, false}) {
        ClipRetargetProject project(scene);
        project.protectsEngine = isProtected;
        project.Reopen();
        REQUIRE(project.ready);
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        const ClipRetargetItem& item = plan.items[0];
        CHECK(item.issue ==
              (isProtected ? ClipRetargetIssue::NotWritable : ClipRetargetIssue::None));
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        if (!isProtected) {
            CHECK(item.issue == ClipRetargetIssue::WriteFailed);
            CHECK(item.diagnostic.code == AssetDiagnosticCode::CrossMountReference);
        }

        CHECK(project.AssetCount() == scene.entries.Size());
    }
}

// 엔진의 뼈대로 엔진 폴더에 만든 클립도 취소하면 지운다.
TEST(ClipRetargetRestore_RemovesTheNewEngineClips) {
    using namespace clip_retarget_restore_tests_file;
    ClipRetargetBatchScene scene("clip-restore-engine-cancel");
    (void)scene.AddClip("Walk", 2);
    (void)scene.AddClip("Run", 2);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetBatchScene::Entry& skeleton = scene.Find("DwarfSkeleton");
    REQUIRE(skeleton.path.TryAssign("/Engine/DwarfSkeleton"));
    REQUIRE(skeleton.file.TryAssign("Engine/Content/DwarfSkeleton.rasset"));
    const AssetId clips[] = {scene.Id("Walk"), scene.Id("Run")};
    ClipRetargetRequest request = scene.Request(clips);
    request.folder = "/Engine/Anims";
    bool isDone = false;
    bool hasRemoved = false;
    for (uint64 attempt = 1; !isDone; attempt += CancelStride) {
        auto source = CancelSource::Create(scene.Memory());
        REQUIRE(source);
        CancellingAllocator cancelling(scene.Memory(), source.Value());
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        cancelling.cancelAt = attempt;
        ClipRetargetContext context = project.Context();
        context.cancel = source.Value().Token();
        const auto ran = RunClipRetarget(context, plan, cancelling);
        isDone = cancelling.attempts < attempt;
        CHECK(ran || ran.Error() == ErrorCode::Cancelled);
        CHECK(project.AssetCount() == scene.entries.Size() + (ran ? 2 : 0));
        hasRemoved = hasRemoved || plan.items[0].state == ClipRetargetState::Removed;
    }

    CHECK(hasRemoved);
}

// 클립이 많으면 도중에 닫은 패키지의 메모리를 거둔다.
TEST(ClipRetargetRestore_FreesTheMemoryOnTheWay) {
    using namespace clip_retarget_restore_tests_file;
    constexpr usize Clips = 66;
    ClipRetargetBatchScene scene("clip-restore-memory");
    Array<AssetId> clips(scene.Memory());
    for (usize index = 0; index < Clips; ++index) {
        StringBuilder<8> name(scene.Memory());
        name.AppendFormat("Clip{}", index);
        (void)scene.AddClip(name.View(), 1);
        REQUIRE(scene.ready && clips.TryPushBack(scene.Id(name.View())));
    }

    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips.View()), scene.Memory(), plan));
    const ObjectRegistry& registry = project.service->Packages().Registry();
    const uint32 before = registry.LastGcReport().reclaimed;
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    // 원본과 새 클립의 패키지와 에셋이다.
    CHECK(registry.LastGcReport().reclaimed >= before + 2 * 64);
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.state == ClipRetargetState::Written);
    }
}

} // namespace rocks::test
