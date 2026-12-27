#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"

#include <AssetDatabase/Tests/EditorPackageSetTestSupport.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/CancelToken.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 계획의 실행이 도중에 실패하거나 취소될 때의 시험이다(Docs/Design/PoseRetarget 6.3절, 6.6절): 새
// 파일은 온전히 있거나 없고, 고쳐 쓰던 에셋은 앞의 것이거나 새것이다.
namespace rocks::test {
namespace clip_retarget_run_tests_file {

using namespace clip_retarget_test;

constexpr StringView SkeletonFile = "Content/Bodies/DwarfSkeleton.rasset";
constexpr float OldRate = 3.0f;
// 쓰기와 할당이 많으므로 띄엄띄엄 실패시킨다. 간격은 반복되는 묶음과 맞물리지 않는 소수다.
constexpr uint32 WriteStride = 17;
constexpr uint64 AllocationStride = 307;
// 실행의 끝에서 패키지를 닫는 할당을 모두 덮는다.
constexpr uint64 ClosingAllocations = 40;

// 새로 만드는 가산 클립과 그 기준 클립, 덮어쓰는 클립, pose를 더해야 하는 뼈대가 있다.
class RunScene {
public:
    explicit RunScene(const char* tag) noexcept : scene(tag) {
        (void)scene.AddClip("Walk", 2);
        AnimationClip* const old = scene.AddClip("Walk_Dwarf", 2);
        (void)scene.AddClip("Idle", 2);
        (void)scene.AddClip("Aim", 2);
        if (!scene.ready) {
            return;
        }

        old->rateScale = OldRate;
        scene.SetSkeleton("Walk_Dwarf", scene.Find("DwarfSkeleton").asset);
        scene.SetBase("Aim", "Idle");
        Skeleton& skeleton = scene.SkeletonOf(RetargetSide::Target);
        skeleton.bones.referencePose[1].translation *= 2.0;
        skeleton.retargetModes[1] = BoneTranslationRetarget::AnimationScaled;
        scene.Write();
        clips[0] = scene.Id("Walk");
        clips[1] = scene.Id("Aim");
        request = scene.Request(clips);
        request.overwrites = true;
    }

    // 실행이 남긴 것이 줄의 상태와 맞고 모두 온전한지 본다.
    void Check(ClipRetargetProject& project, const ClipRetargetPlan& plan) noexcept {
        Array<AssetId> open(scene.Memory());
        REQUIRE(project.service->Packages().CollectOpen(open));
        if (isShortOfMemory && !open.IsEmpty()) {
            // 닫을 메모리가 없던 것이다. 버릴 편집이 있으면 CloseTemporary가 실패한다.
            ++unclosed;
            REQUIRE(project.service->Packages().CloseTemporary({}));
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
            const auto* const clip = project.Asset<AnimationClip>(item.targetPath.View());
            created += isWritten && !item.overwrites ? 1 : 0;
            CHECK((clip != nullptr) == (isWritten || item.overwrites));
            if (clip == nullptr) {
                continue;
            }

            CHECK((clip->rateScale == 1.0f) == isWritten);
            CHECK(clip->retargetSource.IsNone() != isWritten);
            CHECK(item.target == project.IdOf(item.targetPath.View()));
            CHECK(!project.Tracks(item.targetPath.View()).tracks.IsEmpty());
        }

        CHECK(project.AssetCount() == scene.entries.Size() + created);
        const auto* const skeleton = project.Asset<Skeleton>("/Game/Bodies/DwarfSkeleton");
        REQUIRE(skeleton != nullptr);
        CHECK(skeleton->retargetSources.Size() <= 1);
        CHECK(project.ready);
    }

    ClipRetargetBatchScene scene;
    AssetId clips[2];
    ClipRetargetRequest request;
    // 할당을 실패시키는 시험인지다.
    bool isShortOfMemory = false;
    // 패키지를 닫지 못하고 끝난 실행의 수다.
    usize unclosed = 0;
};

usize CountWritten(const ClipRetargetPlan& plan) noexcept {
    usize count = 0;
    for (const ClipRetargetItem& item : plan.items) {
        count += item.state == ClipRetargetState::Written ? 1 : 0;
    }

    return count;
}

// 정한 차례의 할당에서 취소한다. 할당은 실패하지 않는다.
class CancellingAllocator final : public Allocator {
public:
    CancellingAllocator(Allocator& allocator, CancelSource& source) noexcept
        : allocator_(allocator), source_(source) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (++attempts == cancelAt) {
            source_.Cancel();
        }

        return allocator_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return allocator_.Deallocate(address);
    }

    uint64 attempts = 0;
    uint64 cancelAt = 0;

private:
    Allocator& allocator_;
    CancelSource& source_;
};

} // namespace clip_retarget_run_tests_file

// 덮어쓴 클립은 AssetId가 그대로이고 값이 모두 새것이다. 열려 있던 클립도 함께 바뀐다.
TEST(ClipRetargetRun_OverwritesTheClip) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-overwrite");
    REQUIRE(run.scene.ready);
    ClipRetargetProject project(run.scene);
    REQUIRE(project.ready);
    const auto* const open = project.Asset<AnimationClip>("/Game/Anims/Walk_Dwarf");
    REQUIRE(open != nullptr);
    CHECK(open->rateScale == OldRate);
    ClipRetargetPlan plan(run.scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
    REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
    CHECK(CountWritten(plan) == 3);
    CHECK(plan.items[0].overwrites && plan.items[0].target == run.scene.Id("Walk_Dwarf"));
    CHECK(open->rateScale == 1.0f);
    const EditorPackageInfo* const info =
        project.service->Packages().Find(run.scene.Id("Walk_Dwarf"));
    REQUIRE(info != nullptr);
    CHECK(!info->dirty);
    REQUIRE(project.service->Packages().CloseOpened({}));
    run.Check(project, plan);
}

// 계획한 뒤에 바뀐 것은 실행이 다시 본다. 실패한 줄을 필요로 하는 줄도 만들지 않고, 나머지는
// 만든다.
TEST(ClipRetargetRun_LooksAgainBeforeWriting) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-again");
    REQUIRE(run.scene.ready);
    ClipRetargetProject project(run.scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(run.scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 3);
    const ClipRetargetItem& walk = plan.items[0];
    const ClipRetargetItem& idle = plan.items[1];
    const ClipRetargetItem& aim = plan.items[2];
    auto path = run.scene.layout.ParsePath("/Game/Anims/Idle_Dwarf");
    REQUIRE(path);
    const AssetId taken = asset_test::FixedId(0x77);
    REQUIRE(project.service->Packages().Create(path.Value(), GeneratedType<AnimationClip>::Id(),
                                               taken));
    REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
    CHECK(walk.state == ClipRetargetState::Written);
    CHECK(idle.state == ClipRetargetState::Failed && idle.issue == ClipRetargetIssue::PathTaken);
    CHECK(aim.state == ClipRetargetState::Failed &&
          aim.issue == ClipRetargetIssue::DependencyFailed);
    CHECK(project.service->Packages().Find(taken) != nullptr);
    REQUIRE(project.service->Packages().Close(taken));
    run.Check(project, plan);
}

// 덮어쓸 클립에 계획한 뒤에 저장하지 않은 편집이 생기면 그 편집을 지킨다.
TEST(ClipRetargetRun_KeepsTheEditsMadeAfterPlanning) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-edits");
    REQUIRE(run.scene.ready);
    ClipRetargetProject project(run.scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(run.scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
    auto* const open = project.Asset<AnimationClip>("/Game/Anims/Walk_Dwarf");
    REQUIRE(open != nullptr);
    open->rateScale = 7.0f;
    const AssetId id = run.scene.Id("Walk_Dwarf");
    REQUIRE(project.service->Packages().MarkDirty(id));
    REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
    CHECK(plan.items[0].state == ClipRetargetState::Failed);
    CHECK(plan.items[0].issue == ClipRetargetIssue::UnsavedEdits);
    CHECK(open->rateScale == 7.0f && project.service->Packages().Find(id)->dirty);
    CHECK(CountWritten(plan) == 2);
}

TEST(ClipRetargetRun_RejectsAnEmptyContext) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-context");
    REQUIRE(run.scene.ready);
    ClipRetargetProject project(run.scene);
    REQUIRE(project.ready);
    ClipRetargetPlan plan(run.scene.Memory());
    for (uint32 missing = 0; missing < 3; ++missing) {
        ClipRetargetContext context = project.Context();
        context.service = missing == 0 ? nullptr : context.service;
        context.lock = missing == 1 ? nullptr : context.lock;
        context.scheduler = missing == 2 ? nullptr : context.scheduler;
        const auto ran = RunClipRetarget(context, plan, run.scene.Memory());
        CHECK(!ran && ran.Error() == ErrorCode::InvalidArgument);
    }

    // 빈 계획은 아무것도 하지 않는다.
    const AssetId none[] = {asset_test::FixedId(1)};
    ClipRetargetRequest request = run.scene.Request(none);
    REQUIRE(PlanClipRetarget(*project.service, request, run.scene.Memory(), plan));
    REQUIRE(RunClipRetarget(project.Context(), plan, run.scene.Memory()));
    CHECK(project.AssetCount() == run.scene.entries.Size());
    CHECK(project.files.Bytes(SkeletonFile).Size() == run.scene.Find("DwarfSkeleton").bytes.Size());
}

// 쓰기가 어디서 실패해도 남은 파일은 모두 온전하다.
TEST(ClipRetargetRun_LeavesWholeFilesWhenAWriteFails) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-write");
    REQUIRE(run.scene.ready);
    usize fewest = 3;
    uint32 call = 1;
    for (; call < 1000; call += WriteStride) {
        ClipRetargetProject project(run.scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        project.files.faults.failWriteCall = project.files.WriteCalls() + call;
        const auto ran = RunClipRetarget(project.Context(), plan, run.scene.Memory());
        const usize written = CountWritten(plan);
        run.Check(project, plan);
        // 뼈대를 저장하지 못한 것만 실행 전체의 실패다.
        CHECK(ran || written == 0);
        fewest = math::Min(fewest, written);
        if (written == 3) {
            break;
        }
    }

    CHECK(call > WriteStride && call < 1000 && fewest == 0);

    // 만들기, 내려쓰기, 바꿔 넣기가 실패하면 아무것도 바뀌지 않는다.
    platform::FileStatus asset_database_test::MemoryFaults::* const steps[] = {
        &asset_database_test::MemoryFaults::create, &asset_database_test::MemoryFaults::flush,
        &asset_database_test::MemoryFaults::replace};
    for (const auto step : steps) {
        ClipRetargetProject project(run.scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        project.files.faults.*step = asset_database_test::MemoryError;
        CHECK(!RunClipRetarget(project.Context(), plan, run.scene.Memory()));
        CHECK(CountWritten(plan) == 0);
        run.Check(project, plan);
    }
}

// 메모리가 어디서 모자라도 같다.
TEST(ClipRetargetRun_LeavesWholeFilesWithoutMemory) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-memory");
    REQUIRE(run.scene.ready);
    run.isShortOfMemory = true;
    bool isDone = false;
    for (uint64 attempt = 1; !isDone; attempt += AllocationStride) {
        NFailAllocator failing(run.scene.Memory());
        ClipRetargetProject project(run.scene, &failing);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        failing.FailOnAttempt(attempt);
        const auto ran = RunClipRetarget(project.Context(), plan, failing);
        isDone = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(ran || ran.Error() == ErrorCode::OutOfMemory);
        CHECK(!isDone || (ran && CountWritten(plan) == 3));
        run.Check(project, plan);
    }
}

// 다 만든 뒤 패키지를 닫을 메모리가 모자라면 열어 두고, 만든 것은 그대로 성공이다.
TEST(ClipRetargetRun_KeepsTheClipsWhenItCannotClose) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-close");
    REQUIRE(run.scene.ready);
    run.isShortOfMemory = true;
    uint64 total = 0;
    for (uint64 back = 0; back <= ClosingAllocations; ++back) {
        NFailAllocator failing(run.scene.Memory());
        ClipRetargetProject project(run.scene, &failing);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(run.scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, run.request, run.scene.Memory(), plan));
        // 처음에는 실패 없이 끝까지 센다.
        REQUIRE(total == 0 || total > ClosingAllocations);
        failing.FailOnAttempt(total == 0 ? NumericLimits<uint64>::Max() : total + 1 - back);
        const auto ran = RunClipRetarget(project.Context(), plan, failing);
        total = total == 0 ? failing.Attempts() : total;
        failing.DisableFailure();
        const usize before = run.unclosed;
        run.Check(project, plan);
        CHECK(run.unclosed == before || (ran && CountWritten(plan) == 3));
    }

    CHECK(run.unclosed != 0);
}

// 취소하면 새로 만든 것을 지운다. 덮어쓴 것과 뼈대에 더한 pose는 온전히 남는다.
TEST(ClipRetargetRun_RemovesTheNewClipsWhenCancelled) {
    using namespace clip_retarget_run_tests_file;
    RunScene run("clip-run-cancel");
    REQUIRE(run.scene.ready);
    bool isDone = false;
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
        CHECK(!isDone || (ran && CountWritten(plan) == 3));
        for (const ClipRetargetItem& item : plan.items) {
            hasRemoved = hasRemoved || item.state == ClipRetargetState::Removed;
            CHECK(ran || item.overwrites || item.state != ClipRetargetState::Written);
            CHECK(item.state != ClipRetargetState::Failed);
        }

        run.Check(project, plan);
    }

    CHECK(hasRemoved);
}

} // namespace rocks::test
