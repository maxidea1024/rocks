// clip-retarget을 디스크 프로젝트에서 부르는 시험이다(Docs/Design/PoseRetarget 6.5절). 옮긴 값이
// 맞는지는 PoseRetargetTools의 시험이 보고, 여기서는 무엇을 옮기고 쓰는지, 출력, 종료 코드를 본다.
#include "../../PoseRetargetTools/Tests/CompositionRetargetScene.h"
#include "ClipRetargetCommandScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <IkRig/IkRig.generated.h>
#include <ModuleLoader/ModuleLoader.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetCommandlets/ClipRetargetCommandlet.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/Test.h>

namespace rocks::clip_retarget_commandlet_tests_file {

namespace {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;
using namespace rocks::clip_retarget_test;

constexpr StringView Everything = "/Game/Anims";
constexpr StringView OutFolder = "--folder=/Game/Dwarf";
constexpr StringView Walk = "/Game/Anims/Walk";

} // namespace

TEST(ClipRetargetCommand_UsageErrors) {
    ClipRetargetBatchScene content("clip-command-usage");
    ClipRetargetCommandScene scene("clip-command-usage-disk", content);
    REQUIRE(scene.ready);
    CHECK(scene.RunOnly({}) == 2);
    CHECK((scene.captured.out.IsEmpty() && scene.IsFailingWith("usage: clip-retarget")));
    CHECK(scene.Run({}) == 2);
    CHECK(scene.Run({Walk, "--replace-to=A"}) == 2);
    const StringView help[] = {"--help"};
    CHECK(scene.RunOnly(help) == 0);
    CHECK((scene.captured.error.IsEmpty() && !scene.captured.out.IsEmpty()));
    CommandletOutput output = scene.captured.Output();
    CHECK(RunClipRetargetCommand(nullptr, {}, output).Error() == ErrorCode::InvalidArgument);
}

// 계획만 찍고, 만들고, 있는 것을 두고, 덮어쓴다.
TEST(ClipRetargetCommand_MakesAFolder) {
    ClipRetargetBatchScene content("clip-command-make");
    (void)AddAttack(content);
    ClipRetargetCommandScene scene("clip-command-make-disk", content);
    REQUIRE(scene.ready);
    CHECK(scene.Run({Everything, OutFolder, "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Idle -> /Game/Dwarf/Idle_Dwarf: will be written\n"
                         "/Game/Anims/Walk -> /Game/Dwarf/Walk_Dwarf: will be written\n"
                         "/Game/Anims/Attack -> /Game/Dwarf/Attack_Dwarf: will be written\n"
                         "3 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.captured.error.IsEmpty());
    CHECK(!scene.project.DirectoryExists("Content/Dwarf"));

    CHECK(scene.Run({Everything, OutFolder}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Idle -> /Game/Dwarf/Idle_Dwarf: written\n"
                         "/Game/Anims/Walk -> /Game/Dwarf/Walk_Dwarf: written\n"
                         "/Game/Anims/Attack -> /Game/Dwarf/Attack_Dwarf: written\n"
                         "3 written, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.Has("Dwarf/Walk_Dwarf.rasset"));
    CHECK(scene.Has("Dwarf/Idle_Dwarf.rasset") && scene.Has("Dwarf/Attack_Dwarf.rasset"));

    CHECK(scene.Run({Walk, OutFolder}) == 1);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Dwarf/Walk_Dwarf: AlreadyExists: an asset is "
                         "already there; --overwrite replaces it\n"
                         "0 written, 0 used as they are, 0 skipped, 1 failed\n"));
    CHECK(scene.Run({Walk, OutFolder, "--overwrite", "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Dwarf/Walk_Dwarf: will be overwritten\n"
                         "1 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.Run({Walk, OutFolder, "--overwrite"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Dwarf/Walk_Dwarf: overwritten\n"
                         "1 written, 0 used as they are, 0 skipped, 0 failed\n"));
}

// 새 에셋이 원본과 같은 폴더에 있어도 그 폴더를 다시 옮길 수 있다.
TEST(ClipRetargetCommand_MakesTheSameFolderAgain) {
    ClipRetargetBatchScene content("clip-command-again");
    (void)AddAttack(content);
    ClipRetargetCommandScene scene("clip-command-again-disk", content);
    REQUIRE(scene.ready);
    REQUIRE(scene.Run({Everything}) == 0);
    constexpr StringView Skipped = "/Game/Anims/Idle_Dwarf: skipped: it uses another skeleton\n"
                                   "/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: overwritten\n"
                                   "/Game/Anims/Walk_Dwarf: skipped: it uses another skeleton\n"
                                   "/Game/Anims/Attack -> /Game/Anims/Attack_Dwarf: overwritten\n"
                                   "/Game/Anims/Attack_Dwarf: skipped: it uses another skeleton\n"
                                   "3 written, 0 used as they are, 3 skipped, 0 failed\n";
    CHECK(scene.Run({Everything, "--overwrite"}) == 0);
    CHECK(scene.captured.out.View().EndsWith(Skipped));
    CHECK(StringView(scene.captured.out.View())
              .StartsWith("/Game/Anims/Idle -> /Game/Anims/Idle_Dwarf: overwritten\n"));

    // 덮어쓰면 컴포지션이 쓰는 클립도 다시 만든다.
    CHECK(scene.Run({"/Game/Anims/Attack", "--overwrite"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: overwritten\n"
                         "/Game/Anims/Idle -> /Game/Anims/Idle_Dwarf: overwritten\n"
                         "/Game/Anims/Attack -> /Game/Anims/Attack_Dwarf: overwritten\n"
                         "3 written, 0 used as they are, 0 skipped, 0 failed\n"));
}

// 이름을 바꾸는 인자가 새 경로까지 간다. 폴더의 끝에 /가 붙어도 된다.
TEST(ClipRetargetCommand_NamesTheNewAssets) {
    ClipRetargetBatchScene content("clip-command-names");
    (void)content.AddClip("Human_Walk", 2);
    ClipRetargetCommandScene scene("clip-command-names-disk", content);
    REQUIRE(scene.ready);
    CHECK(scene.Run({"/Game/Anims/Human_Walk", "--folder=/Game/Dwarf/", "--replace-from=Human",
                     "--replace-to=Small", "--prefix=A_"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Human_Walk -> /Game/Dwarf/A_Small_Walk_Dwarf: written\n"
                         "1 written, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.Has("Dwarf/A_Small_Walk_Dwarf.rasset"));
}

// 컴포지션이 쓰는 클립은 이미 있으면 그대로 쓴다.
TEST(ClipRetargetCommand_UsesTheClipsThatAreAlreadyThere) {
    ClipRetargetBatchScene content("clip-command-reuse");
    (void)AddAttack(content);
    ClipRetargetCommandScene scene("clip-command-reuse-disk", content);
    REQUIRE(scene.ready);
    REQUIRE(scene.Run({Walk}) == 0);
    CHECK(scene.Run({"/Game/Anims/Attack"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: used as it is\n"
                         "/Game/Anims/Idle -> /Game/Anims/Idle_Dwarf: written\n"
                         "/Game/Anims/Attack -> /Game/Anims/Attack_Dwarf: written\n"
                         "2 written, 1 used as they are, 0 skipped, 0 failed\n"));
}

// 폴더에서 온 것만 건너뛴다. 이름을 적었으면 실패다. 모두 건너뛴 것도 실패다.
TEST(ClipRetargetCommand_SkipsOtherSkeletons) {
    ClipRetargetBatchScene content("clip-command-skip");
    (void)content.AddClip("Slam");
    (void)content.AddClip("Walk");
    content.SetSkeleton("Slam", content.Find("DwarfSkeleton").asset);
    content.AddOther("Notes");
    ClipRetargetCommandScene scene("clip-command-skip-disk", content);
    REQUIRE(scene.ready);
    CHECK(scene.Run({Everything, "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Slam: skipped: it uses another skeleton\n"
                         "/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: will be written\n"
                         "1 to write, 0 used as they are, 1 skipped, 0 failed\n"));

    CHECK(scene.Run({Everything, "/Game/Anims/Slam", "--check"}) == 1);
    CHECK(scene.IsSaying("/Game/Anims/Slam: OtherSkeleton: it uses another skeleton than the "
                         "source mesh\n"
                         "/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: will be written\n"
                         "1 to write, 0 used as they are, 0 skipped, 1 failed\n"));
    // 실패한 것이 있어도 나머지는 만든다.
    CHECK(scene.Run({"/Game/Anims/Slam", Everything}) == 1);
    CHECK(scene.Has("Anims/Walk_Dwarf.rasset") && !scene.Has("Anims/Slam_Dwarf.rasset"));

    REQUIRE(scene.project.RemoveFile("Content/Anims/Walk.rasset"));
    CHECK(scene.Run({Everything, "--check"}) == 1);
    CHECK(scene.IsSaying("/Game/Anims/Slam: skipped: it uses another skeleton\n"
                         "/Game/Anims/Walk_Dwarf: skipped: it uses another skeleton\n"
                         "0 to write, 0 used as they are, 2 skipped, 0 failed\n"));
}

// 이름이 같은 에셋과 폴더는 끝의 /로 가른다. 없는 것은 아무것도 쓰지 않는다.
TEST(ClipRetargetCommand_FindsAssetsAndFolders) {
    ClipRetargetBatchScene content("clip-command-find");
    (void)content.AddClip("Walk");
    (void)content.AddClip("Walk/Fast");
    ClipRetargetCommandScene scene("clip-command-find-disk", content);
    REQUIRE(scene.ready);
    constexpr StringView WalkLine = "/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: will be written\n"
                                    "1 to write, 0 used as they are, 0 skipped, 0 failed\n";
    CHECK(scene.Run({Walk, "--check"}) == 0);
    CHECK(scene.IsSaying(WalkLine));
    // 같은 에셋을 두 번 적어도 한 줄이다.
    CHECK(scene.Run({Walk, Walk, "--check"}) == 0);
    CHECK(scene.IsSaying(WalkLine));
    CHECK(scene.Run({"/Game/Anims/Walk/", "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk/Fast -> /Game/Anims/Walk/Fast_Dwarf: will be written\n"
                         "1 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.Run({"/Game", "--check"}) == 0);
    CHECK(scene.captured.out.View().EndsWith(
        "2 to write, 0 used as they are, 0 skipped, 0 failed\n"));

    for (const StringView missing : {"/Game/Anims/Run", "/Game/Empty", "/Game/Bodies/", "/Nowhere",
                                     "/Game/Anims/Walk/Fast/"}) {
        CHECK(scene.Run({Walk, missing}) == 1);
        CHECK(scene.captured.out.IsEmpty() && scene.IsFailingWith("clip-retarget: NotFound: "));
        CHECK(scene.IsFailingWith(missing));
    }

    for (const StringView wrong : {"/", "Walk"}) {
        CHECK(scene.Run({Walk, wrong}) == 1);
        CHECK(scene.IsFailingWith("clip-retarget: InvalidPath: "));
    }

    CHECK(!scene.Has("Anims/Walk_Dwarf.rasset"));
}

// 옮긴 에셋은 옛 경로로도 찾고 원본마다 경고 한 줄을 쓴다. 옛 경로에 폴더가 생겼으면 그 폴더다.
TEST(ClipRetargetCommand_FollowsAliases) {
    ClipRetargetBatchScene content("clip-command-alias");
    (void)content.AddClip("Walk");
    (void)content.AddClip("Run");
    (void)content.AddClip("High");
    ClipRetargetCommandScene scene("clip-command-alias-disk", content);
    REQUIRE(scene.ready);
    // 에셋이 있는 폴더의 이름으로는 옮길 수 없으므로, Jump를 비운 뒤에 그 이름의 폴더를 만든다.
    constexpr StringView Moves[][2] = {{"/Game/Anims/Walk", "/Game/Moved/Walk"},
                                       {"/Game/Anims/Run", "/Game/Moved/Run"},
                                       {"/Game/Moved/Run", "/Game/Anims/Jump"},
                                       {"/Game/Anims/Jump", "/Game/Moved/Sprint"},
                                       {"/Game/Anims/High", "/Game/Anims/Jump/High"}};
    {
        EditSession session(scene.context);
        REQUIRE(scene.Hold(session));
        for (const auto& move : Moves) {
            AssetMoveResult moved(scene.allocator);
            REQUIRE(session.service->Move(session.lock, move[0], move[1], moved));
        }
    }

    CHECK(scene.Run({"/Game/Anims/Walk", "/Game/Anims/Run", "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Moved/Walk -> /Game/Moved/Walk_Dwarf: will be written\n"
                         "/Game/Moved/Sprint -> /Game/Moved/Sprint_Dwarf: will be written\n"
                         "2 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    for (const StringView old : {"/Game/Anims/Walk", "/Game/Anims/Run"}) {
        auto line = TryFormat(scene.allocator, "clip-retarget: AliasResolved: {}: warning ", old);
        REQUIRE(line);
        CHECK(scene.IsFailingWith(line.Value().View()));
    }

    // 옛 이름과 같은 폴더가 있으면 지금 있는 폴더가 이긴다.
    CHECK(scene.Run({"/Game/Anims/Jump", "--check"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Jump/High -> /Game/Anims/Jump/High_Dwarf: will be written\n"
                         "1 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(scene.captured.error.IsEmpty());

    // 옮길 때도 옛 경로로 끝까지 간다.
    CHECK(scene.Run({"/Game/Anims/Walk", OutFolder}) == 0);
    CHECK(scene.Has("Dwarf/Walk_Dwarf.rasset"));

    // 별칭 표가 깨졌으면 없는 에셋이라고 하지 않고 그 표를 알린다.
    REQUIRE(scene.project.WriteFile("Config/AssetAliases.json", "{"));
    CHECK(scene.Run({"/Game/Anims/Walk", "--check"}) == 1);
    CHECK(scene.IsFailingWith("clip-retarget: CorruptAliasTable: /Game/Anims/Walk: "));
}

// 리타깃 에셋이나 메시가 없거나 타입이 다르면 아무것도 쓰지 않는다.
TEST(ClipRetargetCommand_NeedsTheRetargetAndTheMeshes) {
    ClipRetargetBatchScene content("clip-command-assets");
    (void)content.AddClip("Walk");
    ClipRetargetCommandScene scene("clip-command-assets-disk", content);
    REQUIRE(scene.ready);
    String project(scene.allocator);
    REQUIRE((project.TryAssign("--project=") && project.TryAppend(scene.project.root.Root())));
    constexpr StringView Retarget = "--retarget=/Game/Rigs/HumanToDwarf";
    constexpr StringView Human = "--source-mesh=/Game/Bodies/Human";
    constexpr StringView Dwarf = "--target-mesh=/Game/Bodies/Dwarf";
    const StringView missing[][3] = {{"--retarget=/Game/Rigs/None", Human, Dwarf},
                                     {Retarget, "--source-mesh=/Game/Bodies/None", Dwarf},
                                     {Retarget, Human, "--target-mesh=/Game/Bodies/None"}};
    for (const auto& given : missing) {
        const StringView args[] = {given[0], given[1],          given[2],
                                   Walk,     "--suffix=_Dwarf", project.View()};
        CHECK(scene.RunOnly(args) == 1);
        CHECK(scene.IsFailingWith("None: no package"));
    }

    const StringView wrong[][3] = {{"--retarget=/Game/Rigs/HumanRig", Human, Dwarf},
                                   {Retarget, "--source-mesh=/Game/Bodies/HumanSkeleton", Dwarf},
                                   {Retarget, Human, "--target-mesh=/Game/Anims/Walk"}};
    for (const auto& given : wrong) {
        const StringView args[] = {given[0], given[1],          given[2],
                                   Walk,     "--suffix=_Dwarf", project.View()};
        CHECK(scene.RunOnly(args) == 1);
        CHECK(scene.captured.out.IsEmpty() && scene.IsFailingWith("TypeMismatch"));
    }

    // 실패한 에셋이 인자의 첫째가 아니어도 그 경로를 적는다.
    REQUIRE(scene.project.RemoveFile("Content/Bodies/DwarfSkeleton.rasset"));
    CHECK(scene.Run({Walk}) == 1);
    CHECK(scene.captured.out.IsEmpty() && scene.IsFailingWith(": /Game/Bodies/Dwarf: "));

    CHECK(!scene.Has("Anims/Walk_Dwarf.rasset"));
}

// 프로필과 게임 값이 계산까지 가고, 에셋에 없는 것은 거절한다.
TEST(ClipRetargetCommand_UsesTheProfilesAndTheGameValues) {
    using pose_retarget_fixture::TestLiftStepDefinition;
    REQUIRE(test::ProcessModules().Load("PoseRetargetTestFixtures").IsOk());
    ClipRetargetBatchScene content("clip-command-profile");
    (void)content.AddClip("Walk", 2);
    auto* const lift = content.assets.AddStep<TestLiftStepDefinition>();
    REQUIRE(content.ready && lift != nullptr);
    lift->name = content.assets.Intern("Lift");
    lift->bone = content.assets.Intern("root");
    lift->height = 0.0f;
    const uint32 usual = content.assets.AddProfile("Usual");
    content.assets.Profile(usual).isActiveByDefault = true;
    content.assets.Override(usual, "Lift", "", "height", "10");
    const uint32 raised = content.assets.AddProfile("Raised");
    content.assets.Drive(raised, "Lift", "", "height", "", "raise");
    (void)content.assets.AddGameValue("raise", RetargetGameValueKind::Number);
    REQUIRE(content.assets.ready);
    ClipRetargetCommandScene scene("clip-command-profile-disk", content);
    REQUIRE(scene.ready);

    constexpr StringView WalkDwarf = "/Game/Anims/Walk_Dwarf";
    const auto rootAfter = [&](StringView first, StringView second) noexcept {
        CHECK(scene.Run({Walk, "--overwrite", "--keep-all-bones", first, second}) == 0);
        return scene.FirstTranslation(WalkDwarf, "root");
    };
    const Vec3 lifted = rootAfter("--folder=/Game/Anims", "--wait=1");
    const Vec3 plain = rootAfter("--folder=/Game/Anims", "--profile=none");
    const Vec3 driven = rootAfter("--profile=raised", "--game-value=Raise=25");
    constexpr float Tolerance = 1.0e-2f;
    CHECK(math::Abs((lifted - plain).Length() - 10.0f) <= Tolerance);
    CHECK(math::Abs((driven - plain).Length() - 25.0f) <= Tolerance);

    CHECK(scene.Run({Walk, "--overwrite", "--profile=Rased"}) == 1);
    CHECK(scene.captured.out.IsEmpty());
    CHECK(scene.IsFailingWith("clip-retarget: NotFound: /Game/Rigs/HumanToDwarf: the retarget has "
                              "no profile Rased\n"));
    CHECK(scene.Run({Walk, "--overwrite", "--game-value=lower=1"}) == 1);
    CHECK(scene.IsFailingWith("the retarget has no game value lower\n"));
    CHECK(scene.Run({Walk, "--overwrite", "--game-value=raise"}) == 1);
    CHECK(scene.IsFailingWith("InvalidArgument: --game-value=raise: the value has to be a number"));
    CHECK(scene.Run({Walk, "--overwrite", "--game-value=raise=1,2,3"}) == 1);
    CHECK(scene.IsFailingWith("the value has to be a number"));
    CHECK(scene.Run({Walk, "--overwrite", "--game-value=raise=1", "--game-value=Raise=2"}) == 1);
    CHECK(scene.IsFailingWith("the value is given twice"));
    CHECK((scene.FirstTranslation(WalkDwarf, "root") - driven).Length() == 0.0f);
}

// 움직이지 않은 본은 적지 않고, --keep-all-bones면 적는다.
TEST(ClipRetargetCommand_KeepsAllBonesWhenAsked) {
    ClipRetargetBatchScene content("clip-command-bones");
    (void)content.AddClip("Walk", 2);
    ClipRetargetCommandScene scene("clip-command-bones-disk", content);
    REQUIRE(scene.ready);
    REQUIRE(scene.Run({Walk}) == 0);
    const usize moved = scene.TrackCount("/Game/Anims/Walk_Dwarf");
    REQUIRE(scene.Run({Walk, "--overwrite", "--keep-all-bones"}) == 0);
    const usize all = scene.TrackCount("/Game/Anims/Walk_Dwarf");
    CHECK(moved != 0 && all == content.assets.body.target.Count());
    CHECK(moved < all);
}

// 대상 뼈대에 더한 것을 적는다. 만들었어도 재생할 수 없는 컴포지션은 실패다.
TEST(ClipRetargetCommand_ReportsTheSkeletonAndBrokenCompositions) {
    ClipRetargetBatchScene content("clip-command-slots");
    AnimationComposition* const attack = AddAttack(content);
    REQUIRE(content.ready);
    AddTrack(content, *attack, "Arm");
    AddSlot(content, content.SkeletonOf(RetargetSide::Source), "DefaultGroup", "Arm");
    ClipRetargetCommandScene scene("clip-command-slots-disk", content);
    REQUIRE(scene.ready);
    CHECK(scene.Run({"/Game/Anims/Attack", "--check"}) == 0);
    CHECK(
        StringView(scene.captured.out.View()).Contains("target skeleton: will get the slot Arm\n"));
    CHECK(scene.Run({"/Game/Anims/Attack"}) == 0);
    CHECK(scene.IsSaying("/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: written\n"
                         "/Game/Anims/Idle -> /Game/Anims/Idle_Dwarf: written\n"
                         "/Game/Anims/Attack -> /Game/Anims/Attack_Dwarf: written\n"
                         "target skeleton: got the slot Arm\n"
                         "3 written, 0 used as they are, 0 skipped, 0 failed\n"));

    // 비율이 뼈대와 다른 메시는 pose를 더한다.
    ClipRetargetBatchScene tall("clip-command-pose");
    (void)tall.AddClip("Walk", 2);
    REQUIRE(tall.ready);
    tall.SkeletonOf(RetargetSide::Target).bones.referencePose[1].translation *= 2.0;
    ClipRetargetCommandScene posed("clip-command-pose-disk", tall);
    REQUIRE(posed.ready);
    CHECK(posed.Run({Walk, "--check"}) == 0);
    CHECK(posed.IsSaying("/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: will be written\n"
                         "target skeleton: will get the pose Dwarf\n"
                         "1 to write, 0 used as they are, 0 skipped, 0 failed\n"));
    CHECK(posed.Run({Walk}) == 0);
    CHECK(posed.IsSaying("/Game/Anims/Walk -> /Game/Anims/Walk_Dwarf: written\n"
                         "target skeleton: got the pose Dwarf\n"
                         "1 written, 0 used as they are, 0 skipped, 0 failed\n"));

    // Ghost는 어느 뼈대에도 없는 슬롯이다.
    ClipRetargetBatchScene broken("clip-command-broken");
    AnimationComposition* const haunted = AddAttack(broken);
    REQUIRE(broken.ready);
    AddTrack(broken, *haunted, "Ghost");
    ClipRetargetCommandScene other("clip-command-broken-disk", broken);
    REQUIRE(other.ready);
    CHECK(other.Run({"/Game/Anims/Attack"}) == 1);
    CHECK(other.captured.out.View().EndsWith(
        "/Game/Anims/Attack -> /Game/Anims/Attack_Dwarf: written, but it cannot play\n"
        "3 written, 0 used as they are, 0 skipped, 0 failed\n"));
}

// 계획만 볼 때는 쓰기 잠금이 없어도 된다.
TEST(ClipRetargetCommand_ChecksWithoutTheLock) {
    ClipRetargetBatchScene content("clip-command-lock");
    (void)content.AddClip("Walk", 2);
    ClipRetargetCommandScene scene("clip-command-lock-disk", content);
    REQUIRE(scene.ready);
    EditSession holder(scene.context);
    REQUIRE(scene.Hold(holder));
    CHECK(scene.Run({Walk, "--check"}) == 0);
    CHECK(scene.Run({Walk}) == 1);
    CHECK(scene.captured.out.IsEmpty() && !scene.captured.error.IsEmpty());
}

// 출력이 어디서 실패해도 그 오류로 끝난다. 만든 파일은 온전하다.
TEST(ClipRetargetCommand_StopsWhenTheOutputFails) {
    ClipRetargetBatchScene content("clip-command-output");
    (void)content.AddClip("Walk", 2);
    ClipRetargetCommandScene scene("clip-command-output-disk", content);
    REQUIRE(scene.ready);
    REQUIRE(scene.Run({Walk, "--overwrite"}) == 0);
    const usize tracks = scene.TrackCount("/Game/Anims/Walk_Dwarf");
    // 에셋의 줄과 끝의 수다.
    constexpr uint64 Writes = 2;
    for (uint64 failing = 1; failing <= Writes; ++failing) {
        scene.captured.writes = 0;
        scene.captured.failAtWrite = failing;
        CHECK(scene.Run({Walk, "--overwrite"}) == -1);
        scene.captured.failAtWrite = 0;
        CHECK(scene.TrackCount("/Game/Anims/Walk_Dwarf") == tracks);
    }
}

} // namespace rocks::clip_retarget_commandlet_tests_file
