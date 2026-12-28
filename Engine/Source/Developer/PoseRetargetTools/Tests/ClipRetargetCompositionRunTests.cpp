#include "CancellingAllocator.h"
#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"
#include "CompositionRetargetScene.h"

#include <AssetDatabase/Tests/EditorPackageSetTestSupport.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Core/CancelToken.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 컴포지션을 옮기다가 계획과 달라지거나 실패하거나 취소되는 시험이다(Docs/Design/PoseRetarget
// 6.4절). 파일은 온전히 있거나 없고, 덮어쓰던 에셋은 앞의 것이거나 새것이다.
namespace rocks::test {
namespace clip_retarget_composition_run_tests_file {

using namespace clip_retarget_test;

constexpr StringView AttackDwarf = "/Game/Anims/Attack_Dwarf";
constexpr StringView DwarfSkeleton = "/Game/Bodies/DwarfSkeleton";
constexpr StringView NewSlot = "Arm";
// 쓰기와 할당이 많으므로 띄엄띄엄 실패시킨다. 클립을 옮기지 않으면 할당이 적어 더 촘촘히 한다.
constexpr uint32 WriteStride = 7;
constexpr uint64 AllocationStride = 307;
constexpr uint64 ReuseStride = 31;

// Attack(Walk와 Idle)은 있던 것을 덮어쓰고 슬롯 하나를 뼈대에 더한다. Combo(Walk)는 새로 만든다.
class CompositionRunScene {
public:
    // reusesClips이면 클립은 모두 이미 옮겨져 있다.
    explicit CompositionRunScene(const char* tag, bool reusesClips = false) noexcept : scene(tag) {
        AnimationComposition* const attack = AddAttack(scene);
        AddOldAttack(scene);
        const StringView walk[] = {"Walk"};
        (void)scene.AddComposition("Combo", walk);
        if (!scene.ready) {
            return;
        }

        AddTrack(scene, *attack, NewSlot);
        AddSlot(scene, scene.SkeletonOf(RetargetSide::Source), "DefaultGroup", NewSlot);
        if (reusesClips) {
            for (const StringView name : {"Walk_Dwarf", "Idle_Dwarf"}) {
                (void)scene.AddClip(name, 4);
                scene.SetSkeleton(name, scene.Find("DwarfSkeleton").asset);
            }
        }

        scene.Write();
        assets[0] = scene.Id("Attack");
        assets[1] = scene.Id("Combo");
        request = scene.Request(assets);
        request.overwrites = true;
    }

    // 클립을 그대로 쓰는 계획이다. 덮어쓰기는 컴포지션에만 하도록 두 번에 나눌 수 없으므로 줄을
    // 고친다.
    void ReuseClips(ClipRetargetPlan& plan) const noexcept {
        for (ClipRetargetItem& item : plan.items) {
            if (item.kind == ClipRetargetKind::Clip) {
                item.state = ClipRetargetState::Reused;
                item.overwrites = false;
            }
        }
    }

    // 실행이 남긴 것이 줄의 상태와 맞고 모두 온전한지 본다.
    void Check(ClipRetargetProject& project, const ClipRetargetPlan& plan) noexcept {
        EditorPackageSet& set = project.service->Packages();
        Array<AssetId> open(scene.Memory());
        REQUIRE(set.CollectOpen(open));
        if (isShortOfMemory && !open.IsEmpty()) {
            // 닫을 메모리가 없던 것이다. 버릴 편집이 있으면 CloseTemporary가 실패한다.
            REQUIRE(set.CloseTemporary({}));
            open.Clear();
        }

        CHECK(open.IsEmpty());
        CHECK(!editor_set_test::HasTemporary(project.files));
        project.files.faults = {};
        project.Reopen();
        REQUIRE(project.ready);
        usize created = 0;
        for (const ClipRetargetItem& item : plan.items) {
            const bool isWritten = item.state == ClipRetargetState::Written;
            const bool isThere =
                isWritten || item.overwrites || item.state == ClipRetargetState::Reused;
            created += isWritten && !item.overwrites ? 1 : 0;
            const AssetId id = project.IdOf(item.targetPath.View());
            CHECK(id.IsNull() != isThere);
            CHECK(item.target == id);
            if (isThere && item.kind == ClipRetargetKind::Composition) {
                CheckComposition(project, plan, item);
            }
        }

        CHECK(project.AssetCount() == scene.entries.Size() + created);
        const auto* const skeleton = project.Asset<Skeleton>(DwarfSkeleton);
        REQUIRE(skeleton != nullptr);
        CHECK(skeleton->slotGroups.Size() <= 1);
        CHECK(FindItem(plan, assets[0])->state != ClipRetargetState::Written ||
              skeleton->slotGroups.Size() == 1);
    }

    ClipRetargetBatchScene scene;
    AssetId assets[2];
    ClipRetargetRequest request;
    // 할당을 실패시키는 시험인지다.
    bool isShortOfMemory = false;

private:
    void CheckComposition(ClipRetargetProject& project, const ClipRetargetPlan& plan,
                          const ClipRetargetItem& item) noexcept {
        const auto* const made = project.Asset<AnimationComposition>(item.targetPath.View());
        REQUIRE(made != nullptr);
        CHECK(made->skeleton.Handle() == project.Open(DwarfSkeleton));
        const bool isWritten = item.state == ClipRetargetState::Written;
        CHECK((made->rateScale == 1.0f) == isWritten);
        REQUIRE(made->clips.Size() == (isWritten ? item.clips.Size() : 0));
        for (usize index = 0; index < made->clips.Size(); ++index) {
            const ClipRetargetItem& clip = *FindItem(plan, item.clips[index]);
            const ObjectHandle expected = project.Open(clip.targetPath.View());
            CHECK(!expected.IsNull() && made->clips[index] == expected);
        }
    }
};

usize CountWritten(const ClipRetargetPlan& plan) noexcept {
    usize count = 0;
    for (const ClipRetargetItem& item : plan.items) {
        count += item.state == ClipRetargetState::Written ? 1 : 0;
    }

    return count;
}

} // namespace clip_retarget_composition_run_tests_file

// 계획한 뒤에 원본이나 대상이 바뀌면 그 컴포지션만 만들지 않는다. 뼈대도 바꾸지 않는다.
TEST(ClipRetargetCompositionRun_LooksAgainBeforeWriting) {
    using namespace clip_retarget_composition_run_tests_file;
    enum class Change : uint8 {
        SourceSkeleton,
        SourceClips,
        TargetOpen,
        TargetEdited,
        TargetGone,
        ClipGone
    };
    for (const Change change : {Change::SourceSkeleton, Change::SourceClips, Change::TargetOpen,
                                Change::TargetEdited, Change::TargetGone, Change::ClipGone}) {
        CompositionRunScene run("clip-composition-again");
        REQUIRE(run.scene.ready);
        ClipRetargetProject project(run.scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        REQUIRE(plan.items.Size() == 4 && plan.newSlots.Size() == 1);
        EditorPackageSet& set = project.service->Packages();
        const ObjectAccessContext access = set.Access();
        ClipRetargetIssue expected = ClipRetargetIssue::DependencyFailed;
        if (change == Change::SourceSkeleton || change == Change::SourceClips) {
            const ObjectHandle owner = project.Open("/Game/Anims/Attack");
            const ObjectHandle skeleton = project.Open(DwarfSkeleton);
            auto* const source = project.Asset<AnimationComposition>("/Game/Anims/Attack");
            REQUIRE(source != nullptr);
            if (change == Change::SourceSkeleton) {
                REQUIRE(set.Registry().SetReference(access, owner, source->skeleton, skeleton));
                expected = ClipRetargetIssue::OtherSkeleton;
            } else {
                auto borrow = set.Registry().Resolve<AnimationComposition>(access, owner);
                REQUIRE(borrow);
                REQUIRE(set.Registry().RemoveReferenceAt(access, owner, source->clips, 1));
            }
        } else if (change == Change::TargetOpen || change == Change::TargetEdited) {
            REQUIRE(!project.Open(AttackDwarf).IsNull());
            expected = ClipRetargetIssue::TargetOpen;
            if (change == Change::TargetEdited) {
                REQUIRE(set.MarkDirty(run.scene.Id("Attack_Dwarf")));
                expected = ClipRetargetIssue::UnsavedEdits;
            }
        } else if (change == Change::TargetGone) {
            AssetDeleteResult result(run.scene.Memory());
            REQUIRE(project.service->Delete(run.scene.lock, AttackDwarf, false, result));
            expected = ClipRetargetIssue::NotFound;
        } else {
            // Idle의 자리에 저장하지 않은 새 에셋이 생겨 그 클립을 만들지 못한다.
            auto path = run.scene.layout.ParsePath("/Game/Anims/Idle_Dwarf");
            REQUIRE(path);
            REQUIRE(set.Create(path.Value(), GeneratedType<AnimationClip>::Id(),
                               asset_test::FixedId(0x77)));
        }

        const Span<const uint8> skeleton =
            project.files.Bytes("Content/Bodies/DwarfSkeleton.rasset");
        const usize skeletonBytes = skeleton.Size();
        REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
        const ClipRetargetItem& attack = *FindItem(plan, run.assets[0]);
        CHECK(attack.state == ClipRetargetState::Failed);
        CHECK(attack.issue == expected);
        CHECK(FindItem(plan, run.assets[1])->state == ClipRetargetState::Written);
        CHECK(plan.newSlots.Size() == 1);
        CHECK(project.files.Bytes("Content/Bodies/DwarfSkeleton.rasset").Size() == skeletonBytes);
    }
}

// 그대로 쓰려던 클립이 계획한 뒤에 없어지거나 다른 뼈대로 바뀌면, 그것을 쓰는 컴포지션을 만들지
// 않는다.
TEST(ClipRetargetCompositionRun_LooksAgainAtTheReusedClips) {
    using namespace clip_retarget_composition_run_tests_file;
    for (const bool isDeleted : {false, true}) {
        CompositionRunScene run("clip-composition-reused", true);
        REQUIRE(run.scene.ready);
        ClipRetargetProject project(run.scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        run.ReuseClips(plan);
        constexpr StringView IdleDwarf = "/Game/Anims/Idle_Dwarf";
        if (isDeleted) {
            AssetDeleteResult result(run.scene.Memory());
            REQUIRE(project.service->Delete(run.scene.lock, IdleDwarf, false, result));
        } else {
            const ObjectHandle owner = project.Open(IdleDwarf);
            const ObjectHandle human = project.Open("/Game/Bodies/HumanSkeleton");
            auto* const clip = project.Asset<AnimationClip>(IdleDwarf);
            REQUIRE(clip != nullptr);
            EditorPackageSet& set = project.service->Packages();
            REQUIRE(set.Registry().SetReference(set.Access(), owner, clip->skeleton, human));
        }

        REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
        // Combo는 Walk만 쓴다.
        const ClipRetargetItem& attack = *FindItem(plan, run.assets[0]);
        CHECK(attack.state == ClipRetargetState::Failed);
        CHECK(attack.issue == ClipRetargetIssue::DependencyFailed);
        CHECK(FindItem(plan, run.assets[1])->state == ClipRetargetState::Written);
        CHECK(plan.newSlots.Size() == 1);
    }
}

// 덮어쓰지 않을 때, 계획한 뒤에 같은 경로에 생긴 에셋을 지킨다.
TEST(ClipRetargetCompositionRun_KeepsWhatAppearedAtThePath) {
    using namespace clip_retarget_composition_run_tests_file;
    CompositionRunScene run("clip-composition-appeared");
    REQUIRE(run.scene.ready);
    ClipRetargetProject project(run.scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(run.scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
    auto path = run.scene.layout.ParsePath("/Game/Anims/Combo_Dwarf");
    REQUIRE(path);
    const AssetId taken = asset_test::FixedId(0x77);
    REQUIRE(project.service->Packages().Create(path.Value(),
                                               GeneratedType<AnimationComposition>::Id(), taken));
    REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
    const ClipRetargetItem& combo = *FindItem(plan, run.assets[1]);
    CHECK(combo.state == ClipRetargetState::Failed && combo.issue == ClipRetargetIssue::PathTaken);
    CHECK(combo.target.IsNull());
    CHECK(FindItem(plan, run.assets[0])->state == ClipRetargetState::Written);
    CHECK(plan.newSlots.IsEmpty());
    REQUIRE(project.service->Packages().Find(taken) != nullptr);
    REQUIRE(project.service->Packages().Close(taken));
    run.Check(project, plan);
}

// 쓰기가 어디서 실패해도 남은 파일은 모두 온전하다.
TEST(ClipRetargetCompositionRun_LeavesWholeFilesWhenAWriteFails) {
    using namespace clip_retarget_composition_run_tests_file;
    CompositionRunScene run("clip-composition-write");
    REQUIRE(run.scene.ready);
    usize fewest = 4;
    bool hasOnlyCompositionFailed = false;
    uint32 call = 1;
    for (; call < 1000; call += WriteStride) {
        ClipRetargetProject project(run.scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        project.files.faults.failWriteCall = project.files.WriteCalls() + call;
        (void)RunClipRetarget(project.Context(), plan, run.scene.Memory());
        const usize written = CountWritten(plan);
        run.Check(project, plan);
        fewest = math::Min(fewest, written);
        hasOnlyCompositionFailed = hasOnlyCompositionFailed || written == 3;
        if (written == 4) {
            break;
        }
    }

    CHECK(call > WriteStride && call < 1000 && fewest <= 1 && hasOnlyCompositionFailed);
}

// 메모리가 어디서 모자라도 같다.
TEST(ClipRetargetCompositionRun_LeavesWholeFilesWithoutMemory) {
    using namespace clip_retarget_composition_run_tests_file;
    for (const bool reusesClips : {false, true}) {
        CompositionRunScene run("clip-composition-memory", reusesClips);
        REQUIRE(run.scene.ready);
        run.isShortOfMemory = true;
        const usize all = reusesClips ? 2 : 4;
        bool isDone = false;
        for (uint64 attempt = 1; !isDone; attempt += reusesClips ? ReuseStride : AllocationStride) {
            NFailAllocator failing(run.scene.Memory());
            ClipRetargetProject project(run.scene, &failing);
            REQUIRE(project.ready);
            ClipRetargetPlan plan(run.scene.Memory());
            REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
            if (reusesClips) {
                run.ReuseClips(plan);
            }

            failing.FailOnAttempt(attempt);
            const auto ran = RunClipRetarget(project.Context(), plan, failing);
            isDone = failing.Attempts() < attempt;
            failing.DisableFailure();
            CHECK(ran || ran.Error() == ErrorCode::OutOfMemory);
            CHECK(!isDone || (ran && CountWritten(plan) == all));
            run.Check(project, plan);
        }
    }
}

// 취소하면 새로 만든 것을 지운다. 덮어쓴 컴포지션이 가리키는 새 클립은 남긴다.
TEST(ClipRetargetCompositionRun_KeepsTheClipsOfAnOverwrittenOne) {
    using namespace clip_retarget_composition_run_tests_file;
    CompositionRunScene run("clip-composition-cancel");
    REQUIRE(run.scene.ready);
    bool isDone = false;
    bool hasKept = false;
    bool hasRemoved = false;
    for (uint64 attempt = 1; !isDone; attempt += AllocationStride) {
        auto source = CancelSource::Create(run.scene.Memory());
        REQUIRE(source);
        CancellingAllocator cancelling(run.scene.Memory(), source.Value());
        ClipRetargetProject project(run.scene, &cancelling);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        cancelling.attempts = 0;
        cancelling.cancelAt = attempt;
        ClipRetargetContext context = project.Context();
        context.cancel = source.Value().Token();
        const auto ran = RunClipRetarget(context, plan, cancelling);
        isDone = cancelling.attempts < attempt;
        CHECK(ran || ran.Error() == ErrorCode::Cancelled);
        CHECK(!isDone || (ran && CountWritten(plan) == 4));
        const bool isAttackWritten =
            FindItem(plan, run.assets[0])->state == ClipRetargetState::Written;
        for (const ClipRetargetItem& item : plan.items) {
            CHECK(item.state != ClipRetargetState::Failed);
            hasRemoved = hasRemoved || item.state == ClipRetargetState::Removed;
            if (!ran) {
                const bool isKept = isAttackWritten && !(item.source == run.assets[1]);
                CHECK((item.state == ClipRetargetState::Written) == isKept);
            }
        }

        hasKept = hasKept || (!ran && isAttackWritten);
        run.Check(project, plan);
    }

    CHECK(hasKept && hasRemoved);
}

} // namespace rocks::test
