#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/SkeletonBonePose.h"
#include "SkeletonTreeEditTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 창이 미리보기의 본에 더한 자세의 시험이다(Docs/Design/MeshEditor 17.13절 1·6): 끌기의 기록 하나,
// 실행 취소, 에셋을 건드리지 않는 것, 빼기와 그 명령.
namespace skeleton_bone_pose_tests_file {

using namespace mesh_skeleton_tree_test;
using editor::SkeletonBonePose;

namespace {

// 트리와 명령이 있는 스킨 메시 도구에 본 자세를 더하는 시험대다.
struct PoseBench : SocketTreeBench {
    PoseBench() noexcept {
        records = ready ? History().UndoCount() : 0;
        revision = ready ? Document().Revision() : 0;
        meshDirty = IsDirty(BodyId);
        skeletonDirty = IsDirty(BodySkeletonId);
        if (ready) {
            subscribed = Pose().OnChanged().TryAddLambda([this]() noexcept { ++heard; }).IsOk();
        }
    }

    ~PoseBench() noexcept {
        if (subscribed) {
            pose->OnChanged().Clear();
        }
    }

    editor::EditDocument& Document() noexcept {
        return *assets.scene.bodyDoc;
    }

    editor::TransactionHistory& History() noexcept {
        return Document().History();
    }

    SkeletonBonePose& Pose() noexcept {
        if (!pose) {
            pose = tools.BonePose();
        }

        return *pose;
    }

    // bone을 X로 옮기는 자세다.
    PreviewBoneOffset Moved(StringView bone, double x) noexcept {
        Transform offset;
        offset.translation.x = x;
        return {.bone = assets.scene.Intern(bone), .offset = offset};
    }

    bool Preview(StringView bone, double x) noexcept {
        const PreviewBoneOffset change = Moved(bone, x);
        return Pose().Preview({&change, 1}).IsOk();
    }

    bool Set(StringView bone, double x) noexcept {
        const PreviewBoneOffset change = Moved(bone, x);
        const bool set = Pose().Set("Move", {&change, 1}).IsOk();
        records = History().UndoCount();
        return set;
    }

    double PlaceOf(StringView bone) noexcept {
        return Pose().Find(assets.scene.Intern(bone)).translation.x;
    }

    // 기록이 하나 늘었고 제목이 title인지다. 센 수를 새로 잡는다.
    bool Recorded(StringView title) noexcept {
        const bool added = History().UndoCount() == records + 1 && !History().IsOpen();
        records = History().UndoCount();
        return added && History().NextUndoTitle() == title;
    }

    bool Unchanged() noexcept {
        return History().UndoCount() == records && !History().IsOpen() && !Pose().IsPreviewing();
    }

    bool IsDirty(uint64 id) noexcept {
        const auto* const info = assets.scene.assets.session.Packages().Find(FixedId(id));
        return info == nullptr || info->dirty;
    }

    // 두 에셋의 내용과 저장 표시가 처음 그대로인지다.
    bool AssetsUntouched() noexcept {
        return IsDirty(BodyId) == meshDirty && IsDirty(BodySkeletonId) == skeletonDirty &&
               Document().Revision() == revision;
    }

    SharedPtr<SkeletonBonePose> pose;
    usize records = 0;
    uint64 revision = 0;
    uint32 heard = 0;
    bool meshDirty = false;
    bool skeletonDirty = false;
    bool subscribed = false;
};

} // namespace

// 끄는 동안에는 보이는 목록만 바뀌고 놓을 때 기록 하나를 남긴다. 기록은 에셋을 건드리지 않는다.
TEST(SkeletonBonePose_DragIsOneRecord) {
    PoseBench bench;
    REQUIRE(bench.ready && bench.subscribed && bench.AssetsUntouched());
    const uint64 before = bench.Pose().Revision();
    REQUIRE(bench.Preview("spine", 5.0) && bench.Preview("spine", 8.0));
    CHECK(bench.Pose().IsPreviewing() && bench.PlaceOf("spine") == 8.0 &&
          bench.Pose().CommittedOffsets().IsEmpty() && bench.heard == 2u &&
          bench.Pose().Revision() == before + 2);
    // 앞의 미리 보기는 되돌리고 끌기 전 목록에서 다시 바꾼다.
    REQUIRE(bench.Preview("hand", 3.0));
    CHECK(bench.PlaceOf("spine") == 0.0 && bench.PlaceOf("hand") == 3.0);
    CHECK(bench.History().UndoCount() == bench.records);

    REQUIRE(bench.Pose().Commit("Translate Bone"));
    CHECK(bench.Recorded("Translate Bone") && !bench.Pose().IsPreviewing() &&
          bench.Pose().CommittedOffsets().Size() == 1u && bench.AssetsUntouched());
    REQUIRE(bench.Set("spine", 4.0));
    REQUIRE(bench.assets.Undo());
    CHECK(bench.PlaceOf("spine") == 0.0 && bench.PlaceOf("hand") == 3.0);
    REQUIRE(bench.assets.Undo());
    CHECK(bench.Pose().Offsets().IsEmpty() && bench.Pose().CommittedOffsets().IsEmpty());
    REQUIRE(bench.assets.Redo() && bench.assets.Redo());
    CHECK(bench.PlaceOf("spine") == 4.0 && bench.PlaceOf("hand") == 3.0 && bench.AssetsUntouched());
}

// 제자리로 돌아온 끌기와 버린 끌기는 기록이 없다. 끄는 중에 실행 취소가 적용되면 끌기는 끝나고,
// 뒤늦은 확정은 아무것도 쓰지 않는다.
TEST(SkeletonBonePose_DropsPreview) {
    PoseBench bench;
    REQUIRE(bench.ready && bench.Set("spine", 4.0));
    REQUIRE(bench.Preview("spine", 9.0) && bench.Preview("spine", 4.0));
    REQUIRE(bench.Pose().Commit("Translate Bone"));
    CHECK(bench.Unchanged() && bench.PlaceOf("spine") == 4.0);

    REQUIRE(bench.Preview("spine", 9.0));
    bench.Pose().CancelPreview();
    CHECK(bench.Unchanged() && bench.PlaceOf("spine") == 4.0);
    const uint32 heard = bench.heard;
    bench.Pose().CancelPreview();
    REQUIRE(bench.Pose().Commit("Translate Bone"));
    CHECK(bench.heard == heard && bench.Unchanged());

    REQUIRE(bench.Preview("hand", 9.0) && bench.assets.Undo());
    bench.records = bench.History().UndoCount();
    CHECK(!bench.Pose().IsPreviewing() && bench.Pose().Offsets().IsEmpty());
    REQUIRE(bench.Pose().Commit("Translate Bone"));
    CHECK(bench.Unchanged() && bench.assets.Redo() && bench.PlaceOf("spine") == 4.0);
}

// 항등이 된 본은 목록에서 빠지고, 쓸 수 없는 값은 앞의 미리 보기를 그대로 둔다.
TEST(SkeletonBonePose_KeepsOnlyChanges) {
    PoseBench bench;
    REQUIRE(bench.ready);
    const PreviewBoneOffset three[] = {bench.Moved("root", 1.0), bench.Moved("spine", 2.0),
                                       bench.Moved("hand", 3.0)};
    REQUIRE(bench.Pose().Set("Move", three));
    CHECK(bench.Recorded("Move") && bench.Pose().Offsets().Size() == 3u);
    // 셈의 오차만 남은 값도 항등이다.
    REQUIRE(bench.Set("spine", 1.0e-13));
    CHECK(bench.Pose().Offsets().Size() == 2u && bench.PlaceOf("root") == 1.0 &&
          bench.PlaceOf("hand") == 3.0);

    REQUIRE(bench.Preview("hand", 7.0));
    PreviewBoneOffset broken = bench.Moved("hand", 1.0);
    broken.offset.translation.y = platform::PlatformMath::QuietNaN<double>();
    CHECK(bench.Pose().Preview({&broken, 1}).Error() == ErrorCode::InvalidArgument);
    // float에 담을 수 없는 값은 컴포넌트가 받지 못한다.
    const PreviewBoneOffset huge = bench.Moved("hand", 1.0e39);
    CHECK(huge.offset.IsValid() &&
          bench.Pose().Preview({&huge, 1}).Error() == ErrorCode::InvalidArgument);
    const PreviewBoneOffset nameless{};
    CHECK(bench.Pose().Preview({&nameless, 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.Pose().IsPreviewing() && bench.PlaceOf("hand") == 7.0);

    // 한 번에 정하는 길은 실패를 알리고 끌기 전으로 돌아간다.
    WarningCapture warnings;
    CHECK(bench.Pose().Set("Move", {&broken, 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(warnings.Take() > 0u && bench.Unchanged() && bench.PlaceOf("hand") == 3.0);
}

// 자세는 에셋이 아니라서 고칠 수 없는 문서에서도 바뀐다.
TEST(SkeletonBonePose_WorksOnReadOnlyDocument) {
    PoseBench bench;
    REQUIRE(bench.ready);
    bench.Document().SetReadOnly(true);
    REQUIRE(bench.Set("spine", 4.0));
    CHECK(bench.PlaceOf("spine") == 4.0 && bench.AssetsUntouched());
    REQUIRE(bench.assets.Undo());
    CHECK(bench.Pose().Offsets().IsEmpty());
    bench.Document().SetReadOnly(false);
}

// 창이 먼저 닫히면 남은 기록은 아무 일도 하지 않는다. 놓은 자세는 더 바뀌지 않는다.
TEST(SkeletonBonePose_OutlivedByHistory) {
    PoseBench bench;
    REQUIRE(bench.ready && bench.Set("spine", 4.0) && bench.Preview("spine", 6.0));
    bench.Pose().Release();
    CHECK(!bench.Pose().IsPreviewing() && bench.PlaceOf("spine") == 4.0);
    const uint32 heard = bench.heard;
    REQUIRE(bench.assets.Undo());
    CHECK(bench.PlaceOf("spine") == 4.0 && bench.heard == heard);
    CHECK(!bench.Pose().CanResetAll() && !bench.Pose().CanReset(bench.State().Selection().Items()));
    const PreviewBoneOffset change = bench.Moved("spine", 9.0);
    CHECK(bench.Pose().Preview({&change, 1}).Error() == ErrorCode::NotReady);

    // 자세 자체가 없어진 뒤의 기록이다.
    auto made = SharedPtr<SkeletonBonePose>::TryMake(bench.assets.scene.allocator,
                                                     bench.assets.scene.allocator);
    REQUIRE(made && made.Value()->Start({.document = &bench.Document()}));
    CHECK(made.Value()->Start({.document = &bench.Document()}).Error() == ErrorCode::AlreadyExists);
    REQUIRE(made.Value()->Set("Move", {&change, 1}));
    made.Value().Reset();
    CHECK(bench.assets.Undo() && bench.AssetsUntouched());
}

// 할당이 실패한 자리마다 끌기 전으로 돌아가고 기록이 없다.
TEST(SkeletonBonePose_AllocationFailures) {
    // 실행 취소 기록이 이 할당자의 목록을 쥐므로 시험대보다 오래 산다.
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    PoseBench bench;
    REQUIRE(bench.ready);
    auto made = SharedPtr<SkeletonBonePose>::TryMake(allocator, allocator);
    REQUIRE(made && made.Value()->Start({.document = &bench.Document()}));
    SkeletonBonePose& pose = *made.Value();
    const PreviewBoneOffset first = bench.Moved("spine", 1.0);
    REQUIRE(pose.Set("Move", {&first, 1}));
    bench.records = bench.History().UndoCount();
    const PreviewBoneOffset second = bench.Moved("spine", 2.0);
    uint32 failures = 0;
    WarningCapture warnings;
    for (uint32 attempt = 1; attempt < 32; ++attempt) {
        allocator.FailFromAttempt(attempt);
        const bool set = pose.Set("Move", {&second, 1}).IsOk();
        allocator.DisableFailure();
        if (set) {
            break;
        }

        ++failures;
        CHECK(warnings.Take() > 0u && !pose.IsPreviewing() && !bench.History().IsOpen() &&
              bench.History().UndoCount() == bench.records &&
              pose.Find(second.bone).translation.x == 1.0);
    }

    CHECK(failures > 0u && pose.Find(second.bone).translation.x == 2.0 && bench.Recorded("Move"));
    pose.Release();
}

// 고른 본의 자세를 빼는 메뉴와 키, 모두 빼는 키다. 뺄 것이 없으면 꺼져 있다.
TEST(SkeletonBonePose_ResetCommands) {
    PoseBench bench;
    REQUIRE(bench.ready && bench.Set("spine", 4.0) && bench.Set("hand", 5.0));
    const editor::SkeletonCommands& commands = *bench.tools.Commands();
    bench.OpenMenu(*bench.Bone("root"));
    CHECK(!bench.IsMenuEnabled("Reset Bone Transforms") &&
          !commands.CanRun(editor::SkeletalMeshResetBoneTransformsCommand) &&
          commands.CanRun(editor::SkeletalMeshResetAllBoneTransformsCommand));
    bench.CloseMenu();
    bench.OpenMenu(*bench.Bone("spine"));
    REQUIRE(bench.RunMenu("Reset Bone Transforms"));
    CHECK(bench.Recorded("Reset Bone Transforms") && bench.PlaceOf("spine") == 0.0 &&
          bench.PlaceOf("hand") == 5.0);
    REQUIRE(bench.assets.Undo());
    bench.records = bench.History().UndoCount();

    // 본과 함께 고른 다른 종류의 항목은 뜻이 없다.
    bench.Click(*bench.Bone("spine"));
    bench.ClickHeld(*bench.Bone("hand"), input::Key::LeftControl);
    bench.ClickHeld(*bench.Row(SkeletonItemKind::VirtualBone, "VB hand"), input::Key::LeftControl);
    bench.Press(input::Key::I, input::Key::LeftControl);
    CHECK(bench.Recorded("Reset Bone Transforms") && bench.Pose().Offsets().IsEmpty());
    bench.Press(input::Key::I, input::Key::LeftControl);
    bench.Press(input::Key::I, input::Key::LeftControl, input::Key::LeftShift);
    CHECK(bench.Unchanged());

    REQUIRE(bench.assets.Undo());
    bench.records = bench.History().UndoCount();
    bench.Click(*bench.Bone("root"));
    // 끄던 값도 함께 사라진다.
    REQUIRE(bench.Preview("root", 1.0));
    bench.Press(input::Key::I, input::Key::LeftControl, input::Key::LeftShift);
    CHECK(bench.Recorded("Reset All Bone Transforms") && bench.Pose().Offsets().IsEmpty());
    REQUIRE(bench.assets.Undo());
    CHECK(bench.PlaceOf("root") == 0.0 && bench.PlaceOf("spine") == 4.0 &&
          bench.PlaceOf("hand") == 5.0 && bench.AssetsUntouched());
}

} // namespace skeleton_bone_pose_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
