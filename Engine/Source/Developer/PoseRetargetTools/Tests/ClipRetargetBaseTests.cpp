#include "CancellingAllocator.h"
#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/Test.h>

// 새 클립이 가리키는 기준 클립과, 이미 있던 에셋을 지키는 시험이다(Docs/Design/PoseRetarget 6.3절,
// 6.4절).
namespace rocks::test {
namespace clip_retarget_base_tests_file {

using namespace clip_retarget_test;

constexpr float OldRate = 3.0f;
constexpr uint64 CancelStride = 211;

// Aim이 Lean을, Lean이 Idle을 기준으로 삼는다. existing의 클립은 대상 뼈대를 쓴다.
bool FillBases(ClipRetargetBatchScene& scene, std::initializer_list<StringView> existing) noexcept {
    for (const StringView name : {"Aim", "Lean", "Idle"}) {
        (void)scene.AddClip(name, 2);
    }

    for (const StringView name : existing) {
        AnimationClip* const clip = scene.AddClip(name, 2);
        if (!scene.ready) {
            return false;
        }

        clip->rateScale = OldRate;
        scene.SetSkeleton(name, scene.Find("DwarfSkeleton").asset);
    }

    scene.SetBase("Aim", "Lean");
    scene.SetBase("Lean", "Idle");
    scene.Write();
    return scene.ready;
}

const ClipRetargetItem* FindItem(const ClipRetargetPlan& plan, AssetId source) noexcept {
    for (const ClipRetargetItem& item : plan.items) {
        if (item.source == source) {
            return &item;
        }
    }

    return nullptr;
}

ObjectHandle BaseOf(ClipRetargetProject& project, StringView path) noexcept {
    const auto* const clip = project.Asset<AnimationClip>(path);
    return clip != nullptr ? clip->additive.basePoseClip.Handle() : ObjectHandle{};
}

} // namespace clip_retarget_base_tests_file

// 앞서 옮긴 기준 클립이 있으면 그것을 쓴다. 그것의 기준 클립은 옮기지 않는다.
TEST(ClipRetargetBase_UsesTheClipThatIsAlreadyThere) {
    using namespace clip_retarget_base_tests_file;
    ClipRetargetBatchScene scene("clip-base-reuse");
    REQUIRE(FillBases(scene, {"Lean_Dwarf"}));
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Aim")};
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 2);
    const ClipRetargetItem* const lean = FindItem(plan, scene.Id("Lean"));
    const ClipRetargetItem* const aim = FindItem(plan, scene.Id("Aim"));
    REQUIRE(lean != nullptr && aim != nullptr);
    CHECK(lean->state == ClipRetargetState::Reused && lean->issue == ClipRetargetIssue::None);
    CHECK(lean->isAdded && !lean->overwrites && lean->target == scene.Id("Lean_Dwarf"));
    CHECK(aim->state == ClipRetargetState::Planned && aim->issue == ClipRetargetIssue::None);
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(lean->state == ClipRetargetState::Reused && aim->state == ClipRetargetState::Written);
    CHECK(project.AssetCount() == scene.entries.Size() + 1);
    project.Reopen();
    REQUIRE(project.ready);
    CHECK(BaseOf(project, "/Game/Anims/Aim_Dwarf") == project.Open("/Game/Anims/Lean_Dwarf"));
    const auto* const kept = project.Asset<AnimationClip>("/Game/Anims/Lean_Dwarf");
    REQUIRE(kept != nullptr);
    CHECK(kept->rateScale == OldRate);

    // 덮어쓰기로 했으면 새로 옮긴다.
    ClipRetargetRequest request = scene.Request(clips);
    request.overwrites = true;
    ClipRetargetPlan again(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), again));
    REQUIRE(again.items.Size() == 3);
    CHECK(FindItem(again, scene.Id("Lean"))->overwrites);
}

// 고른 클립은 있는 것으로 대신하지 않는다. 만들지 않을 클립의 기준 클립도 옮기지 않는다.
TEST(ClipRetargetBase_DoesNotReuseWhatWasAskedFor) {
    using namespace clip_retarget_base_tests_file;
    ClipRetargetBatchScene scene("clip-base-asked");
    REQUIRE(FillBases(scene, {"Lean_Dwarf", "Aim_Dwarf"}));
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(scene.Memory());
    const AssetId clips[] = {scene.Id("Aim"), scene.Id("Lean")};
    ClipRetargetRequest request = scene.Request(clips);
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 2);
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.issue == ClipRetargetIssue::AlreadyExists);
        CHECK(item.state == ClipRetargetState::Planned);
    }

    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(project.AssetCount() == scene.entries.Size());

    request.assets = {clips, 1};
    ClipRetargetPlan alone(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), alone));
    CHECK(alone.items.Size() == 1);
}

// 원본 뼈대의 클립은 기준 클립으로도, 덮어쓸 클립으로도 쓰지 못한다.
TEST(ClipRetargetBase_RejectsAClipOfAnotherSkeleton) {
    using namespace clip_retarget_base_tests_file;
    ClipRetargetBatchScene scene("clip-base-skeleton");
    REQUIRE(FillBases(scene, {"Lean_Dwarf"}));
    scene.SetSkeleton("Lean_Dwarf", scene.Find("HumanSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId clips[] = {scene.Id("Aim")};
    for (const bool overwrites : {false, true}) {
        ClipRetargetRequest request = scene.Request(clips);
        request.overwrites = overwrites;
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        const ClipRetargetItem* const lean = FindItem(plan, scene.Id("Lean"));
        REQUIRE(lean != nullptr);
        CHECK(lean->issue == ClipRetargetIssue::TargetSkeleton);
        CHECK(lean->state == ClipRetargetState::Planned && !lean->overwrites);
        CHECK(FindItem(plan, scene.Id("Aim"))->issue == ClipRetargetIssue::DependencyFailed);
    }
}

// 계획한 뒤에 기준 클립의 뼈대나 원본의 참조가 바뀌면 만들지 않는다.
TEST(ClipRetargetBase_LooksAtTheReferencesAgain) {
    using namespace clip_retarget_base_tests_file;
    enum class Change : uint8 {
        ReusedSkeleton,
        SourceBase,
        SourceSkeleton
    };
    for (const Change change :
         {Change::ReusedSkeleton, Change::SourceBase, Change::SourceSkeleton}) {
        ClipRetargetBatchScene scene("clip-base-change");
        REQUIRE(FillBases(scene, {"Lean_Dwarf"}));
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(scene.Memory());
        const AssetId clips[] = {scene.Id("Aim")};
        REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
        EditorPackageSet& set = project.service->Packages();
        const ObjectHandle owner = project.Open(
            change == Change::ReusedSkeleton ? "/Game/Anims/Lean_Dwarf" : "/Game/Anims/Aim");
        const ObjectHandle skeleton =
            project.Open(change == Change::ReusedSkeleton ? "/Game/Bodies/HumanSkeleton"
                                                          : "/Game/Bodies/DwarfSkeleton");
        const ObjectHandle idle = project.Open("/Game/Anims/Idle");
        REQUIRE(asset_test::WithBorrow<AnimationClip>(
            set.Registry(), owner, [&](AnimationClip& clip) noexcept {
                return change == Change::SourceBase
                           ? set.Registry()
                                 .SetReference(set.Access(), owner, clip.additive.basePoseClip,
                                               idle)
                                 .IsOk()
                           : set.Registry()
                                 .SetReference(set.Access(), owner, clip.skeleton, skeleton)
                                 .IsOk();
            }));
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        const ClipRetargetItem* const aim = FindItem(plan, scene.Id("Aim"));
        CHECK(aim->state == ClipRetargetState::Failed);
        CHECK(aim->issue == (change == Change::SourceSkeleton
                                 ? ClipRetargetIssue::OtherSkeleton
                                 : ClipRetargetIssue::DependencyFailed));
        CHECK(project.AssetCount() == scene.entries.Size());
    }
}

// 열려 있던 클립을 덮어쓰면 그것이 새로 가리키는 클립도 열려 있다.
TEST(ClipRetargetBase_KeepsTheReferencesOfAnOpenClip) {
    using namespace clip_retarget_base_tests_file;
    for (const uint32 workers : {0u, 3u}) {
        ClipRetargetBatchScene scene("clip-base-open");
        REQUIRE(FillBases(scene, {"Aim_Dwarf"}));
        ClipRetargetProject project(scene);
        REQUIRE(project.ready && project.StartWorkers(workers));
        const auto* const open = project.Asset<AnimationClip>("/Game/Anims/Aim_Dwarf");
        REQUIRE(open != nullptr);
        CHECK(open->additive.basePoseClip.Handle().IsNull());
        ClipRetargetPlan plan(scene.Memory());
        const AssetId clips[] = {scene.Id("Aim")};
        ClipRetargetRequest request = scene.Request(clips);
        request.overwrites = true;
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
        CHECK(open->rateScale == 1.0f);
        EditorPackageSet& set = project.service->Packages();
        // 닫힌 패키지를 거둔 뒤에도 기준 클립과 그것의 기준 클립이 살아 있다.
        REQUIRE(set.Registry().Collect(set.Access()));
        const auto* const lean = asset_test::Pointer<AnimationClip>(
            set.Registry(), open->additive.basePoseClip.Handle());
        REQUIRE(lean != nullptr);
        CHECK(lean->Id() == project.IdOf("/Game/Anims/Lean_Dwarf"));
        const auto* const idle = asset_test::Pointer<AnimationClip>(
            set.Registry(), lean->additive.basePoseClip.Handle());
        REQUIRE(idle != nullptr);
        CHECK(idle->Id() == project.IdOf("/Game/Anims/Idle_Dwarf"));
        CHECK(asset_test::Pointer<Skeleton>(set.Registry(), open->skeleton.Handle()) != nullptr);
        // 원본과 리타깃 에셋은 닫힌다: 열린 것은 세 클립과 대상 뼈대다.
        Array<AssetId> left(scene.Memory());
        REQUIRE(set.CollectOpen(left));
        CHECK(left.Size() == 4);
    }
}

// 취소해도, 덮어쓴 클립이 가리키는 새 기준 클립은 남긴다. 나머지 새 클립은 지운다.
TEST(ClipRetargetBase_KeepsTheBaseOfAnOverwrittenClip) {
    using namespace clip_retarget_base_tests_file;
    ClipRetargetBatchScene scene("clip-base-cancel");
    REQUIRE(FillBases(scene, {"Aim_Dwarf"}));
    // Aim보다 뒤에 도는 클립이다.
    (void)scene.AddClip("Late", 2);
    scene.SetBase("Late", "Aim");
    scene.Write();
    REQUIRE(scene.ready);
    const AssetId clips[] = {scene.Id("Aim"), scene.Id("Late")};
    ClipRetargetRequest request = scene.Request(clips);
    request.overwrites = true;
    bool isDone = false;
    bool hasKept = false;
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
        const bool isAimWritten =
            FindItem(plan, scene.Id("Aim"))->state == ClipRetargetState::Written;
        project.Reopen();
        REQUIRE(project.ready);
        for (const StringView name : {"Lean", "Idle"}) {
            const ClipRetargetItem& base = *FindItem(plan, scene.Id(name));
            const bool isThere = !project.Open(base.targetPath.View()).IsNull();
            CHECK(isThere == isAimWritten);
            CHECK((base.state == ClipRetargetState::Written) == isThere);
            CHECK(base.target.IsNull() != isThere);
            hasRemoved = hasRemoved || base.state == ClipRetargetState::Removed;
        }

        CHECK(BaseOf(project, "/Game/Anims/Aim_Dwarf").IsNull() != isAimWritten);
        hasKept = hasKept || (!ran && isAimWritten);
    }

    CHECK(hasKept && hasRemoved);
}

} // namespace rocks::test
