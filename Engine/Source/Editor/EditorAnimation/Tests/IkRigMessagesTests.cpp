#include "../Private/Rig/IkRigMessages.h"
#include "../Private/Rig/IkRigSnapshot.h"
#include "IkRigEditsTestBench.h"

#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRigBindIssue.h>
#include <IkRig/IkRigIssue.h>
#include <IkRigTools/RigTemplateMatch.h>

// IK Rig 창의 Output Log에 보이는 글의 시험이다(Docs/Design/IkRig 6.10절).
namespace rocks::editor {
namespace {

using namespace ik_rig_edits_test_support;

struct MessagesBench : RigBench {
    MessagesBench() noexcept
        : snapshot(env.allocator),
          messages(env.allocator, TextContextSnapshot::Source(),
                   IkRigMessages::RevealHandler::CreateLambda(
                       [this](const IkRigMessageTarget& target) noexcept { opened = target; })) {
        if (!ready) {
            return;
        }

        solver = AddSolver<FullBodyIkSolverDefinition>();
        hand = AddGoal("hand", "hand_l", Span<const ObjectHandle>(&solver, 1));
        foot = AddGoal("foot", "hand_l", Span<const ObjectHandle>(&solver, 1));
        CHECK(snapshot.Read(Packages(), Asset(RigId)));
    }

    NamePool& Names() noexcept {
        return *Packages().Registry().Names();
    }

    Result<void> Show(Span<const IkRigIssue> issues, Span<const IkRigBindIssue> bound) noexcept {
        return messages.ShowIssues(issues, bound, snapshot, Names());
    }

    bool Shows(usize index, StringView place, StringView text) const noexcept {
        const MessageLogMessageView line = messages.At(index);
        return line.location.name == place && line.text == text;
    }

    IkRigSnapshot snapshot;
    IkRigMessageTarget opened;
    IkRigMessages messages;
    ObjectHandle solver;
    Name hand;
    Name foot;
};

} // namespace

TEST(EditorAnimation_IkRigMessages_NamesWhatAnIssueIsAbout) {
    MessagesBench bench;
    REQUIRE(bench.ready);
    const IkRigIssue issues[] = {
        {.kind = IkRigIssue::Kind::UnusedGoal, .goal = 1},
        {.kind = IkRigIssue::Kind::MissingBone, .solver = 0, .item = 1, .field = "settings.bones"},
        {.kind = IkRigIssue::Kind::EmptyExcludedBone, .item = 2},
    };
    REQUIRE(bench.Show(issues, {}));
    REQUIRE(bench.messages.Count() == 3);
    CHECK(bench.messages.IssueCount() == 3);
    CHECK(bench.Shows(0, "foot", "The goal is not connected to any solver."));
    CHECK(bench.Shows(1, "1 - Full Body IK", "The solver needs a bone. (Bones 2)"));
    CHECK(bench.Shows(2, "Excluded Bone 3", "An excluded bone has no name."));

    bench.messages.Open(0);
    CHECK((bench.opened == IkRigMessageTarget{.goal = bench.foot}));
    bench.messages.Open(1);
    CHECK((bench.opened == IkRigMessageTarget{.solver = bench.solver}));
    CHECK(!bench.messages.CanOpen(2));

    StringBuilder<128> copied(bench.env.allocator);
    REQUIRE(bench.messages.AppendCopyText(0, copied));
    CHECK(copied.View() == "Warning: foot: The goal is not connected to any solver.");
}

TEST(EditorAnimation_IkRigMessages_GoalsOnTheSameMissingBoneKeepTheirOwnLine) {
    MessagesBench bench;
    REQUIRE(bench.ready);
    const Name bone = bench.Intern("hand_l");
    const IkRigBindIssue issues[] = {
        {.issue = IkBindIssue::MissingBone, .name = bone},
        {.issue = IkBindIssue::MissingBone, .name = bone},
        {.issue = IkBindIssue::GoalWithoutBone, .name = bench.hand, .solver = 0},
    };
    REQUIRE(bench.Show({}, issues));
    REQUIRE(bench.messages.Count() == 3);
    CHECK(bench.Shows(0, "hand", "The bone is not in the preview mesh. (hand_l)"));
    CHECK(bench.Shows(1, "foot", "The bone is not in the preview mesh. (hand_l)"));
    CHECK(bench.Shows(2, "1 - Full Body IK",
                      "The bone of the goal is not in the preview mesh. (hand)"));
}

TEST(EditorAnimation_IkRigMessages_TheSameIssuesKeepTheVersion) {
    MessagesBench bench;
    REQUIRE(bench.ready);
    const IkRigIssue issues[] = {{.kind = IkRigIssue::Kind::UnusedGoal, .goal = 0}};
    REQUIRE(bench.Show(issues, {}));
    const uint64 shown = bench.messages.Version();
    REQUIRE(bench.Show(issues, {}));
    CHECK(bench.messages.Version() == shown);
    REQUIRE(bench.Show({}, {}));
    CHECK(bench.messages.Version() != shown);
    CHECK(bench.messages.Count() == 0);
}

TEST(EditorAnimation_IkRigMessages_NotesStayAheadOfTheIssues) {
    MessagesBench bench;
    REQUIRE(bench.ready);
    const IkRigIssue issues[] = {{.kind = IkRigIssue::Kind::UnusedGoal, .goal = 0}};
    REQUIRE(bench.Show(issues, {}));

    RigTemplateMatch match(bench.env.allocator);
    match.templateName = "UE5 Mannequin";
    match.score = 0.75;
    REQUIRE(match.missingBones.TryPushBack("spine_05"));
    REQUIRE(match.movedBones.TryPushBack(bench.Intern("neck_01")));
    REQUIRE(match.extendedChains.TryPushBack({.chain = bench.Intern("Spine"), .boneCount = 2}));
    REQUIRE(bench.messages.ShowTemplate(match, bench.Names()));
    REQUIRE(bench.messages.AddGoalsWithoutChain(Span<const Name>(&bench.foot, 1), bench.Names()));
    REQUIRE(bench.messages.Count() == 6);
    CHECK(bench.messages.IssueCount() == 1);
    CHECK(bench.messages.At(0).severity == MessageLogSeverity::Info);
    CHECK(bench.Shows(0, "",
                      "Used the UE5 Mannequin template. 75% of the skeletal structure matches."));
    CHECK(bench.Shows(1, "",
                      "spine_05 was not found in this skeleton, but is used by UE5 Mannequin."));
    CHECK(bench.Shows(2, "", "neck_01 has a different parent in the template: UE5 Mannequin."));
    CHECK(bench.Shows(3, "Spine", "The Spine chain was expanded beyond the template by 2 bones."));
    CHECK(bench.Shows(4, "foot", "No retarget chain was found for the goal foot."));
    CHECK(bench.Shows(5, "hand", "The goal is not connected to any solver."));

    REQUIRE(bench.Show({}, {}));
    CHECK(bench.messages.Count() == 5);
    bench.messages.ClearNotes();
    CHECK(bench.messages.Count() == 0);
}

} // namespace rocks::editor
