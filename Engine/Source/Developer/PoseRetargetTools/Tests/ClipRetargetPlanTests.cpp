#include "ClipRetargetBatchScene.h"
#include "ClipRetargetProject.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Time/DateTime.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/ClipRetargetBatch.h>
#include <TestSupport/Test.h>

// 옮길 클립의 계획의 시험이다: 만들 수 없는 까닭마다 하나씩(Docs/Design/PoseRetarget 6.3절의 표).
namespace rocks::test {
namespace clip_retarget_plan_tests_file {

using namespace clip_retarget_test;

// source 줄의 까닭이다. 줄이 없으면 NotFound 줄과 헷갈리지 않게 시험을 실패시킨다.
ClipRetargetIssue IssueOf(const ClipRetargetPlan& plan, AssetId source) noexcept {
    for (const ClipRetargetItem& item : plan.items) {
        if (item.source == source) {
            return item.issue;
        }
    }

    CHECK(false);
    return ClipRetargetIssue::None;
}

ErrorCode PlanError(ClipRetargetProject& project, const ClipRetargetRequest& request) noexcept {
    ClipRetargetPlan plan(project.scene.Memory());
    AssetDiagnostic failure;
    const auto planned =
        PlanClipRetarget(*project.service, request, project.scene.Memory(), plan, &failure);
    // 실패하면 나가는 계획은 그대로다.
    CHECK(planned || (plan.items.IsEmpty() && plan.retarget.IsNull()));
    return planned ? ErrorCode::None : planned.Error();
}

// request로 계획한 한 클립의 까닭이다.
ClipRetargetIssue PlanOne(ClipRetargetProject& project, StringView name,
                          const ClipRetargetRequest& request) noexcept {
    ClipRetargetPlan plan(project.scene.Memory());
    if (!PlanClipRetarget(*project.service, request, project.scene.Memory(), plan)) {
        CHECK(false);
        return ClipRetargetIssue::None;
    }

    return IssueOf(plan, project.scene.Id(name));
}

} // namespace clip_retarget_plan_tests_file

// 새 경로를 짓는다. 폴더, 이름 바꾸기, 앞뒤에 붙이는 말이 차례대로 쓰인다. 같은 것을 두 번 골라도
// 줄은 하나다.
TEST(ClipRetargetPlan_NamesTheNewClips) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-names");
    (void)scene.AddClip("Human_Walk_Human");
    (void)scene.AddClip("Run");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const uint32 writes = project.files.WriteCalls();
    const AssetId clips[] = {scene.Id("Run"), scene.Id("Human_Walk_Human"), scene.Id("Run")};
    ClipRetargetRequest request = scene.Request(clips);
    request.folder = "/Game/New/Deep";
    request.replaceFrom = "human";
    request.replaceTo = "Dwarf";
    request.prefix = "A_";
    request.suffix = "_01";
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 2);
    CHECK(plan.items[0].sourcePath.View() == "/Game/Anims/Run");
    CHECK(plan.items[0].targetPath.View() == "/Game/New/Deep/A_Run_01");
    CHECK(plan.items[1].targetPath.View() == "/Game/New/Deep/A_Dwarf_Walk_Dwarf_01");
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.issue == ClipRetargetIssue::None && item.target.IsNull());
        CHECK(item.state == ClipRetargetState::Planned && item.baseClip.IsNull());
    }

    CHECK(plan.retargetSource.IsNone() && !plan.addsRetargetSource);
    // 계획은 아무것도 쓰지 않고, 읽으려고 연 것을 닫는다.
    CHECK(project.files.WriteCalls() == writes);
    Array<AssetId> open(scene.Memory());
    REQUIRE(project.service->Packages().CollectOpen(open));
    CHECK(open.IsEmpty());

    // 폴더의 끝에 /가 하나 붙어도 같다.
    request.folder = "/Game/New/Deep/";
    ClipRetargetPlan again(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), again));
    CHECK(again.items[0].targetPath.View() == plan.items[0].targetPath.View());
    for (const StringView wrong : {"/", "/Game/New//"}) {
        request.folder = wrong;
        CHECK(PlanOne(project, "Run", request) == ClipRetargetIssue::InvalidPath);
    }

    // 없던 폴더에도 쓴다.
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    CHECK(project.files.Has("Content/New/Deep/A_Run_01.rasset"));
}

// 옮길 수 없는 원본이다. 나머지 줄은 그대로 만들 수 있다.
TEST(ClipRetargetPlan_RejectsTheSourcesThatCannotMove) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-sources");
    for (const StringView name : {"Walk", "Broken", "Other"}) {
        (void)scene.AddClip(name);
    }

    scene.AddOther("Table");
    REQUIRE(scene.ready);
    scene.SetSkeleton("Other", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    // 색인한 뒤에 파일이 잘렸다.
    const ClipRetargetBatchScene::Entry& broken = scene.Find("Broken");
    project.files.Remove(broken.file.View());
    REQUIRE(project.files.AddFile(broken.file.View(),
                                  broken.bytes.View().Left(broken.bytes.Size() / 2)));
    const AssetId missing = asset_test::FixedId(1);
    const AssetId clips[] = {missing, broken.id, scene.Id("Table"), scene.Id("Other"),
                             scene.Id("Walk")};
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 5);
    CHECK(IssueOf(plan, missing) == ClipRetargetIssue::NotFound);
    CHECK(IssueOf(plan, broken.id) == ClipRetargetIssue::Unreadable);
    CHECK(IssueOf(plan, scene.Id("Table")) == ClipRetargetIssue::UnsupportedType);
    CHECK(IssueOf(plan, scene.Id("Other")) == ClipRetargetIssue::OtherSkeleton);
    CHECK(IssueOf(plan, scene.Id("Walk")) == ClipRetargetIssue::None);
    CHECK(plan.items[1].diagnostic.error != ErrorCode::None);

    // 만들 수 없는 줄은 건너뛴다.
    REQUIRE(RunClipRetarget(project.Context(), plan, scene.Memory()));
    for (const ClipRetargetItem& item : plan.items) {
        CHECK(item.state == (item.source == scene.Id("Walk") ? ClipRetargetState::Written
                                                             : ClipRetargetState::Planned));
    }

    CHECK(project.AssetCount() == scene.entries.Size() + 1);
}

TEST(ClipRetargetPlan_RejectsThePathsThatCannotBeWritten) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-paths");
    for (const StringView name : {"Walk", "Run", "Hop", "Hopx", "Hopxx", "Tab", "Walk_Dwarf"}) {
        (void)scene.AddClip(name);
    }

    scene.AddOther("Table");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId walk[] = {scene.Id("Walk")};
    const AssetId tab[] = {scene.Id("Tab")};
    ClipRetargetRequest request = scene.Request(walk);

    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::AlreadyExists);
    request.suffix = "?";
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::InvalidPath);
    request.suffix = "_New";
    request.folder = "Anims";
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::InvalidPath);

    // 자기 자신과, 함께 옮기는 다른 원본의 자리다. 덮어쓰기로도 되지 않는다.
    request = scene.Request(walk);
    request.suffix = {};
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::IsSource);
    const AssetId both[] = {scene.Id("Walk"), scene.Id("Run")};
    request.assets = both;
    request.replaceFrom = "Walk";
    request.replaceTo = "Run";
    request.overwrites = true;
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::IsSource);

    // 새 경로가 셋 다 같다.
    const AssetId hops[] = {scene.Id("Hop"), scene.Id("Run"), scene.Id("Hopx"), scene.Id("Hopxx")};
    request = scene.Request(hops);
    request.replaceFrom = "x";
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    CHECK(IssueOf(plan, scene.Id("Hop")) == ClipRetargetIssue::SameTarget);
    CHECK(IssueOf(plan, scene.Id("Hopx")) == ClipRetargetIssue::SameTarget);
    CHECK(IssueOf(plan, scene.Id("Hopxx")) == ClipRetargetIssue::SameTarget);
    CHECK(IssueOf(plan, scene.Id("Run")) == ClipRetargetIssue::None);

    // 다른 타입의 에셋이 있다.
    request = scene.Request(tab);
    request.suffix = "le";
    request.overwrites = true;
    CHECK(PlanOne(project, "Tab", request) == ClipRetargetIssue::PathTaken);

    // 아직 저장하지 않은 새 에셋이 있다.
    request.suffix = "_Unsaved";
    auto path = scene.layout.ParsePath("/Game/Anims/Tab_Unsaved");
    REQUIRE(path);
    REQUIRE(project.service->Packages().Create(path.Value(), GeneratedType<AnimationClip>::Id(),
                                               asset_test::FixedId(0x77)));
    CHECK(PlanOne(project, "Tab", request) == ClipRetargetIssue::PathTaken);

    // 옛 이름의 별칭이 있다.
    auto aliases = project.service->Aliases(AssetMount::Game);
    auto created = DateTime::TryFromTicks(scene.clock.now);
    REQUIRE(aliases && created);
    const AssetAliasInput added[] = {
        {"/Game/Anims/Tab_Old", scene.Id("Walk"), created.Value(), 90}};
    bool isNotDurable = false;
    REQUIRE(aliases.Value()->Write(project.files, scene.lock, {}, added, isNotDurable));
    request.suffix = "_Old";
    CHECK(PlanOne(project, "Tab", request) == ClipRetargetIssue::PathTaken);
    request.suffix = "_Free";
    CHECK(PlanOne(project, "Tab", request) == ClipRetargetIssue::None);
}

TEST(ClipRetargetPlan_RejectsTheClipsThatCannotBeOverwritten) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-overwrite");
    for (const StringView name : {"Walk", "Walk_Dwarf"}) {
        (void)scene.AddClip(name);
    }

    scene.SetSkeleton("Walk_Dwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    ClipRetargetRequest request = scene.Request(clips);
    request.overwrites = true;
    {
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        ClipRetargetPlan plan(scene.Memory());
        REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
        CHECK(plan.items[0].issue == ClipRetargetIssue::None && plan.items[0].overwrites);
        CHECK(plan.items[0].target == scene.Id("Walk_Dwarf"));

        project.files.faults.readOnlyPath = "Content/Anims/Walk_Dwarf.rasset";
        CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::NotWritable);
        project.files.faults.readOnlyPath = nullptr;

        REQUIRE(!project.Open("/Game/Anims/Walk_Dwarf").IsNull());
        REQUIRE(project.service->Packages().MarkDirty(scene.Id("Walk_Dwarf")));
        CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::UnsavedEdits);
    }

    // 임포트한 클립이다. 원본이 없는 기록은 도구가 만든 것이라 막지 않는다.
    const ImportSourceInput sources[] = {{"source", "Raw", "Walk.fbx", ContentHash{}, 1}};
    const ImportOutputInput outputs[] = {
        {"clip", scene.Id("Walk_Dwarf"), GeneratedType<AnimationClip>::Id()}};
    ImportRecordInput input;
    input.owner = scene.Id("Walk_Dwarf");
    input.importerId = Guid{0x434c4950, 1};
    input.importerName = "ClipImporter";
    input.importerVersion = 1;
    input.sources = sources;
    input.outputs = outputs;
    for (const bool isGenerated : {false, true}) {
        input.sources = Span<const ImportSourceInput>(sources).Left(isGenerated ? 0 : 1);
        auto record = WriteImportRecord(scene.Memory(), scene.Id("Walk_Dwarf"), input);
        REQUIRE(record);
        PackageWriteOptions options = asset_test::EditorOptions();
        options.bulkSource = &scene.bulk;
        options.importRecord = record.Value().View();
        ClipRetargetBatchScene::Entry& imported = scene.Find("Walk_Dwarf");
        imported.bytes =
            asset_test::Write(scene.Memory(), scene.assets.registry, imported.package, options);
        ClipRetargetProject project(scene);
        REQUIRE(project.ready);
        CHECK(PlanOne(project, "Walk", request) ==
              (isGenerated ? ClipRetargetIssue::None : ClipRetargetIssue::Imported));
    }
}

// 기준 클립을 만들 수 없으면 그것을 쓰는 클립도 만들지 않는다.
TEST(ClipRetargetPlan_FollowsTheBaseClips) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-base");
    for (const StringView name :
         {"First", "Second", "Third", "Outside", "Lost", "Foreign", "Top", "Middle", "Fine"}) {
        (void)scene.AddClip(name);
    }

    REQUIRE(scene.ready);
    scene.SetBase("First", "Second");
    scene.SetBase("Second", "Third");
    scene.SetBase("Third", "First");
    scene.SetBase("Outside", "First");
    scene.SetBase("Lost", {});
    scene.SetSkeleton("Foreign", scene.Find("DwarfSkeleton").asset);
    scene.SetBase("Top", "Middle");
    scene.SetBase("Middle", "Foreign");
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId clips[] = {scene.Id("Outside"), scene.Id("Lost"), scene.Id("Top"),
                             scene.Id("Fine")};
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, scene.Request(clips), scene.Memory(), plan));
    CHECK(plan.items.Size() == 9);
    for (const StringView name : {"First", "Second", "Third"}) {
        CHECK(IssueOf(plan, scene.Id(name)) == ClipRetargetIssue::BaseClipCycle);
    }

    CHECK(IssueOf(plan, scene.Id("Outside")) == ClipRetargetIssue::DependencyFailed);
    CHECK(IssueOf(plan, scene.Id("Lost")) == ClipRetargetIssue::DependencyFailed);
    CHECK(IssueOf(plan, scene.Id("Foreign")) == ClipRetargetIssue::OtherSkeleton);
    CHECK(IssueOf(plan, scene.Id("Middle")) == ClipRetargetIssue::DependencyFailed);
    CHECK(IssueOf(plan, scene.Id("Top")) == ClipRetargetIssue::DependencyFailed);
    CHECK(IssueOf(plan, scene.Id("Fine")) == ClipRetargetIssue::None);
}

// 클립마다의 잘못이 아니면 계획이 실패한다.
TEST(ClipRetargetPlan_FailsWithoutItsAssets) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-assets");
    (void)scene.AddClip("Walk");
    REQUIRE(scene.ready);
    Skeleton& skeleton = scene.SkeletonOf(RetargetSide::Target);
    skeleton.bones.referencePose[1].translation *= 2.0;
    skeleton.retargetModes[1] = BoneTranslationRetarget::AnimationScaled;
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    ClipRetargetRequest request = scene.Request(clips);
    CHECK(PlanError(project, request) == ErrorCode::None);
    request.retarget = asset_test::FixedId(1);
    CHECK(PlanError(project, request) == ErrorCode::NotFound);
    request.retarget = scene.Id("Walk");
    CHECK(PlanError(project, request) == ErrorCode::TypeMismatch);
    request = scene.Request(clips);
    request.sourceMesh = scene.Id("HumanSkeleton");
    CHECK(PlanError(project, request) == ErrorCode::TypeMismatch);
    request = scene.Request(clips);
    request.targetMesh = AssetId{};
    CHECK(PlanError(project, request) != ErrorCode::None);

    // 뼈대에 pose를 더해야 하는데 저장할 수 없다.
    request = scene.Request(clips);
    project.files.faults.readOnlyPath = "Content/Bodies/DwarfSkeleton.rasset";
    CHECK(PlanError(project, request) != ErrorCode::None);
    project.files.faults.readOnlyPath = nullptr;
    REQUIRE(!project.Open("/Game/Bodies/DwarfSkeleton").IsNull());
    REQUIRE(project.service->Packages().MarkDirty(scene.Id("DwarfSkeleton")));
    CHECK(PlanError(project, request) == ErrorCode::Busy);
}

// 뼈대가 없는 메시로는 옮길 수 없다.
TEST(ClipRetargetPlan_FailsForAMeshWithoutASkeleton) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-mesh");
    (void)scene.AddClip("Walk");
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.Find("Dwarf").asset;
    REQUIRE(asset_test::WithBorrow<SkeletalMesh>(
        scene.assets.registry, mesh, [&](SkeletalMesh& value) noexcept {
            return scene.assets.registry
                .SetReference(scene.assets.access, mesh, value.skeleton, ObjectHandle{})
                .IsOk();
        }));
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    const AssetId clips[] = {scene.Id("Walk")};
    CHECK(PlanError(project, scene.Request(clips)) == ErrorCode::InvalidArgument);
}

// 앞서 만든 클립을 함께 골라도 그 자리에 다시 쓸 수 있다. 뼈대가 달라 원본이 아니다.
TEST(ClipRetargetPlan_IgnoresWhatWasMadeBefore) {
    using namespace clip_retarget_plan_tests_file;
    ClipRetargetBatchScene scene("clip-plan-again");
    (void)scene.AddClip("Walk");
    (void)scene.AddClip("Walk_Dwarf");
    REQUIRE(scene.ready);
    scene.SetSkeleton("Walk_Dwarf", scene.Find("DwarfSkeleton").asset);
    scene.Write();
    REQUIRE(scene.ready);
    ClipRetargetProject project(scene);
    REQUIRE(project.ready);
    // 빈 id는 아무 자리도 차지하지 않는다.
    const AssetId clips[] = {scene.Id("Walk_Dwarf"), scene.Id("Walk"), AssetId{}};
    ClipRetargetRequest request = scene.Request(clips);
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::AlreadyExists);
    request.overwrites = true;
    ClipRetargetPlan plan(scene.Memory());
    REQUIRE(PlanClipRetarget(*project.service, request, scene.Memory(), plan));
    REQUIRE(plan.items.Size() == 3);
    const ClipRetargetItem& walk = *FindItem(plan, scene.Id("Walk"));
    CHECK(walk.issue == ClipRetargetIssue::None && walk.overwrites);
    CHECK(walk.target == scene.Id("Walk_Dwarf"));
    CHECK(IssueOf(plan, scene.Id("Walk_Dwarf")) == ClipRetargetIssue::OtherSkeleton);
    CHECK(IssueOf(plan, AssetId{}) == ClipRetargetIssue::NotFound);

    // 비어 있는 자리도 빈 id의 것이 아니다.
    request.suffix = "_New";
    CHECK(PlanOne(project, "Walk", request) == ClipRetargetIssue::None);
}

} // namespace rocks::test
