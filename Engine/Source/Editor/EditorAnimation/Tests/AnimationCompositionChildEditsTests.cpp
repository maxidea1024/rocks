#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionChildTestBench.h"

#include <Platform/File.h>

// 파생 컴포지션을 읽고 클립을 바꾸는 시험이다(Docs/Design/AnimationComposition 14.5절).
namespace rocks::editor::animation_composition_child_edits_tests {

using namespace animation_composition_edits_test_support;

constexpr StringView Title = "Replace";

struct ChildBench : CompositionBench {
    ChildBench() noexcept {
        ready = ready && MakeChild(*this);
        (void)edits.Revision();
    }

    // 다시 읽은 뒤의 이름이다.
    bool Shows(StringView base, StringView upper) noexcept {
        (void)edits.Revision();
        return Order(0, base) && Order(1, upper);
    }

    bool HasOnly(AnimationCompositionIssue issue) noexcept {
        (void)edits.Revision();
        return edits.Problems().Size() == 1 && edits.Problems()[0].diagnostic.issue == issue;
    }
};

TEST(EditorAnimation_ChildCompositionReadsTheParent) {
    ChildBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(edits.IsChild() && !edits.CanEdit() && edits.CanSubstitute());
    CHECK(edits.Parent() == bench.Asset(BaseId) && edits.ParentAsset() == FixedId(BaseId));
    CHECK(edits.Problems().IsEmpty() && edits.UnusedSubstitutions().IsEmpty());
    CHECK(bench.Shows("Walk,Run,Jog", "Jog") && edits.Draft().Length() == 2.5);
    CHECK(edits.Draft().Sections().Size() == 2 && edits.Draft().Events().Events().Size() == 1);
    CHECK(edits.ParentClip(0, 1) == FixedId(RunId) && edits.ParentClip(1, 0) == FixedId(JogId));
    CHECK(edits.ParentClip(0, 3).IsNull() && edits.ParentClip(2, 0).IsNull());
    CHECK(!edits.IsSubstituted(0, 0) && edits.CanReplaceClip(0, 0) && !edits.CanReplaceClip(0, 3));

    bool isMerged = false;
    CHECK(edits.ReadComposition(Delegate<void(const AnimationComposition&)>::CreateLambda(
        [&isMerged](const AnimationComposition& composition) noexcept {
            isMerged = composition.slotTracks.Size() == 2 && composition.clips.Size() == 3;
        })));
    CHECK(isMerged);

    // 구성은 고칠 수 없다.
    CHECK(edits.Edit("Move", CompositionBench::MoveOne(0, 0, 1.0)).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(bench.failures == 1 && bench.History().UndoCount() == 0);
}

// 독립 컴포지션에는 부모의 일이 없다.
TEST(EditorAnimation_ChildCompositionNeedsAParent) {
    CompositionBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(!edits.IsChild() && edits.Parent().IsNull() && edits.ParentAsset().IsNull());
    CHECK(!edits.CanSubstitute() && edits.CanReplaceClip(0, 0) && !edits.IsSubstituted(0, 0));
    CHECK(edits.Substitute(Title, FixedId(WalkId), FixedId(RunId)).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(edits.Detach("Detach").Error() == ErrorCode::PermissionDenied);
    CHECK(bench.failures == 2 && bench.History().UndoCount() == 0);
}

TEST(EditorAnimation_ChildCompositionSubstitutes) {
    ChildBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    const uint32 walk = edits.SegmentNumber(0, 0);
    const uint32 run = edits.SegmentNumber(0, 1);
    REQUIRE(edits.Substitute(Title, FixedId(WalkId), FixedId(SprintId)));
    CHECK(bench.Shows("Sprint,Run,Jog", "Jog") && edits.IsSubstituted(0, 0));
    CHECK(edits.HasSubstitution(FixedId(WalkId)) && !edits.HasSubstitution(FixedId(RunId)));
    // 타임라인은 그대로이고 같은 세그먼트로 남는다.
    CHECK(edits.Draft().Length() == 2.5 && edits.Draft().SegmentStart(0, 1) == 1.0);
    CHECK(edits.SegmentNumber(0, 0) == walk && edits.SegmentNumber(0, 1) == run);
    CHECK(bench.History().UndoCount() == 1 && SubstitutionCount(bench) == 1);

    // 이미 그 값이면 기록하지 않는다.
    REQUIRE(edits.Substitute(Title, FixedId(WalkId), FixedId(SprintId)));
    CHECK(bench.History().UndoCount() == 1);

    // 같은 클립을 쓰는 세그먼트는 줄이 달라도 함께 바뀐다.
    REQUIRE(edits.Substitute(Title, FixedId(JogId), FixedId(SprintId)));
    CHECK(bench.Shows("Sprint,Run,Sprint", "Sprint"));
    // 다른 클립으로 다시 바꿔도 항목은 하나다.
    REQUIRE(edits.Substitute(Title, FixedId(WalkId), FixedId(RunId)));
    CHECK(bench.Shows("Run,Run,Sprint", "Sprint") && SubstitutionCount(bench) == 2);

    REQUIRE(bench.History().Undo() && bench.History().Undo());
    CHECK(bench.Shows("Sprint,Run,Jog", "Jog") && edits.SegmentNumber(0, 0) == walk);
    REQUIRE(bench.History().Undo());
    CHECK(bench.Shows("Walk,Run,Jog", "Jog") && SubstitutionCount(bench) == 0);
    REQUIRE(bench.History().Redo());
    CHECK(bench.Shows("Sprint,Run,Jog", "Jog") && edits.SegmentNumber(0, 0) == walk);

    // 부모의 클립을 고르면 항목을 지운다.
    REQUIRE(edits.Substitute(Title, FixedId(WalkId), FixedId(WalkId)));
    CHECK(bench.Shows("Walk,Run,Jog", "Jog") && SubstitutionCount(bench) == 0);
    CHECK(edits.Problems().IsEmpty() && bench.failures == 0);
}

// 겹쳐 적힌 것도 한 번에 정리한다.
TEST(EditorAnimation_ChildCompositionRepairsRepeatedEntries) {
    ChildBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddSubstitution(bench, WalkId, SprintId) && AddSubstitution(bench, WalkId, RunId));
    CHECK(bench.HasOnly(AnimationCompositionIssue::Substitution));
    CHECK(bench.edits.FindSegmentIssue(0, 0) != nullptr);
    CHECK(bench.edits.FindSegmentIssue(0, 1) == nullptr);
    REQUIRE(bench.edits.Substitute(Title, FixedId(WalkId), FixedId(SprintId)));
    CHECK(SubstitutionCount(bench) == 1 && bench.edits.Problems().IsEmpty());
    REQUIRE(AddSubstitution(bench, WalkId, RunId));
    REQUIRE(bench.edits.Substitute(Title, FixedId(WalkId), FixedId(WalkId)));
    CHECK(SubstitutionCount(bench) == 0 && bench.Shows("Walk,Run,Jog", "Jog"));
}

TEST(EditorAnimation_ChildCompositionChecksAdditiveTypes) {
    ChildBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(edits.FitsSubstitution(FixedId(WalkId), AdditiveType::None));
    CHECK(!edits.FitsSubstitution(FixedId(WalkId), AdditiveType::LocalSpace));

    // 가산인 줄에서 하나만 바꾸면 종류가 같아야 한다. 모두 바꾸면 가산이기만 하면 된다.
    REQUIRE(bench.Change<AnimationComposition>(
        bench.Asset(BaseId), [&](AnimationComposition& base) noexcept {
            const auto lean =
                AddAnimationCompositionClip(bench.Packages().Registry(), bench.Packages().Access(),
                                            bench.Asset(BaseId), bench.Asset(LeanId));
            return lean && base.slotTracks[1].segments.TryPushBack(
                               CompositionBench::Segment(lean.Value(), 1.0f));
        }));
    REQUIRE(bench.Shows("Walk,Run,Jog", "Jog,Lean"));
    CHECK(!edits.FitsSubstitution(FixedId(LeanId), AdditiveType::MeshSpaceRotation));
    REQUIRE(bench.Change<AnimationComposition>(
        bench.Asset(BaseId), [](AnimationComposition& base) noexcept {
            return base.slotTracks[1].segments.TryRemoveAt(0).IsOk();
        }));
    REQUIRE(bench.Shows("Walk,Run,Jog", "Lean"));
    CHECK(edits.FitsSubstitution(FixedId(LeanId), AdditiveType::MeshSpaceRotation));
    CHECK(!edits.FitsSubstitution(FixedId(LeanId), AdditiveType::None));
}

// 쓸 수 없는 바꾸기는 그 세그먼트의 문제다. 부모의 클립이 남는다.
TEST(EditorAnimation_ChildCompositionShowsABadReplacement) {
    ChildBench bench;
    REQUIRE(bench.ready && AddSubstitution(bench, RunId, GallopId));
    CHECK(bench.HasOnly(AnimationCompositionIssue::Substitution));
    CHECK(bench.Shows("Walk,Run,Jog", "Jog") && !bench.edits.IsSubstituted(0, 1));
    CHECK(bench.edits.FindSegmentIssue(0, 1) != nullptr);
    CHECK(bench.edits.FindSegmentIssue(0, 0) == nullptr);
    CHECK(bench.edits.IsProblemOf(bench.edits.Problems()[0], 0, 1));
    CHECK(bench.edits.HasSubstitution(FixedId(RunId)) && bench.edits.CanSubstitute());
    REQUIRE(bench.edits.Substitute(Title, FixedId(RunId), FixedId(RunId)));
    CHECK(bench.edits.Problems().IsEmpty() && SubstitutionCount(bench) == 0);
}

// 부모를 고치고 되돌리는 동안 자식의 화면만 바뀐다. 자식은 저장할 것이 생기지 않는다.
TEST(EditorAnimation_ChildCompositionFollowsTheParent) {
    ChildBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    EditorPackageSet& packages = bench.Packages();
    const ObjectHandle base = bench.Asset(BaseId);
    const auto shorten = RecordedWrite::CreateLambda([&]() noexcept {
        return WriteObject<AnimationComposition>(
            packages.Registry(), packages.Access(), base,
            [](AnimationComposition& parent) noexcept {
                return parent.slotTracks[0].segments.TryRemoveAt(1);
            });
    });
    REQUIRE(EditRecorded(bench.History(), packages, "Shorten", Span<const ObjectHandle>(&base, 1),
                         shorten));
    CHECK(bench.Shows("Walk,Jog", "Jog") && edits.Draft().Length() == 1.5);
    REQUIRE(packages.Find(FixedId(CompositionId)) != nullptr);
    CHECK(packages.Find(FixedId(BaseId))->dirty && !packages.Find(FixedId(CompositionId))->dirty);
    REQUIRE(bench.History().Undo());
    CHECK(bench.Shows("Walk,Run,Jog", "Jog"));

    // 부모가 쓰지 않게 된 바꾸기는 문제가 아니다. 지울 수 있게 알린다.
    REQUIRE(edits.Substitute(Title, FixedId(RunId), FixedId(SprintId)));
    REQUIRE(EditRecorded(bench.History(), packages, "Shorten", Span<const ObjectHandle>(&base, 1),
                         shorten));
    (void)edits.Revision();
    // 쓰지 않는 클립은 부모의 목록에 남아 있으면 쓰는 것이다.
    CHECK(edits.UnusedSubstitutions().IsEmpty());
    REQUIRE(bench.History().Undo());
    REQUIRE(AddSubstitution(bench, GallopId, SprintId));
    (void)edits.Revision();
    REQUIRE(edits.UnusedSubstitutions().Size() == 1);
    CHECK(edits.UnusedSubstitutions()[0] == FixedId(GallopId) && edits.Problems().IsEmpty());
    REQUIRE(edits.Substitute(Title, FixedId(GallopId), FixedId(GallopId)));
    CHECK(edits.UnusedSubstitutions().IsEmpty() && SubstitutionCount(bench) == 1);
}

TEST(EditorAnimation_ChildCompositionDetaches) {
    ChildBench bench;
    REQUIRE(bench.ready);
    AnimationCompositionEdits& edits = bench.edits;
    REQUIRE(edits.Substitute(Title, FixedId(WalkId), FixedId(SprintId)));
    REQUIRE(edits.Detach("Detach"));
    CHECK(!edits.IsChild() && edits.CanEdit() && !edits.CanSubstitute());
    CHECK(bench.Shows("Sprint,Run,Jog", "Jog") && edits.Problems().IsEmpty());
    CHECK(bench.Reads([](const AnimationComposition& composition) noexcept {
        return composition.parent.Handle().IsNull() && composition.substitutions.IsEmpty() &&
               composition.slotTracks.Size() == 2 && composition.events.Size() == 1;
    }));
    // 이제 부모를 고쳐도 그대로다.
    REQUIRE(bench.Change<AnimationComposition>(
        bench.Asset(BaseId), [](AnimationComposition& base) noexcept {
            return base.slotTracks[0].segments.TryRemoveAt(1).IsOk();
        }));
    CHECK(bench.Shows("Sprint,Run,Jog", "Jog"));
    REQUIRE(edits.Edit("Move", CompositionBench::MoveOne(0, 0, 5.0)));
    CHECK(bench.Shows("Run,Jog,Sprint", "Jog"));

    REQUIRE(bench.History().Undo() && bench.History().Undo());
    CHECK(bench.Shows("Sprint,Jog", "Jog") && edits.IsChild() && SubstitutionCount(bench) == 1);
    REQUIRE(bench.History().Redo());
    CHECK(!edits.IsChild() && bench.Shows("Sprint,Run,Jog", "Jog") && bench.failures == 0);
}

// 부모로 쓸 수 없으면 빈 화면과 문제 하나다. 바로잡으면 다시 이어진다.
TEST(EditorAnimation_ChildCompositionRejectsAChildAsParent) {
    ChildBench bench;
    REQUIRE(bench.ready && bench.Create<AnimationComposition>("/Game/Root", ExtraId));
    AnimationCompositionEdits& edits = bench.edits;
    const auto setParent = [&](ObjectHandle parent) noexcept {
        return bench.Change<AnimationComposition>(
            bench.Asset(BaseId), [&](AnimationComposition& base) noexcept {
                return bench.Packages()
                    .Registry()
                    .SetReference(bench.Packages().Access(), bench.Asset(BaseId), base.parent,
                                  parent)
                    .IsOk();
            });
    };
    REQUIRE(setParent(bench.Asset(ExtraId)));
    CHECK(bench.HasOnly(AnimationCompositionIssue::Parent));
    CHECK(edits.IsChild() && edits.Parent().IsNull() && edits.ParentAsset() == FixedId(BaseId));
    CHECK(edits.Draft().TrackCount() == 0 && !edits.CanEdit() && !edits.CanSubstitute());
    CHECK(!edits.ReadComposition({}));
    CHECK(edits.Detach("Detach").Error() == ErrorCode::PermissionDenied);
    REQUIRE(setParent({}));
    CHECK(bench.Shows("Walk,Run,Jog", "Jog") && edits.Problems().IsEmpty());
    CHECK(edits.CanSubstitute());
}

// 부모의 파일이 없어도 창이 열리고 찾던 부모를 안다.
TEST(EditorAnimation_ChildCompositionOpensWithoutTheParentFile) {
    ChildBench bench;
    REQUIRE(bench.ready);
    bench.edits.Release();
    bench.editing.Reset();
    bench.document = nullptr;
    bench.assets.session.Close();
    const String file = bench.assets.ContentPath("Base.rasset");
    REQUIRE(platform::PhysicalFileSystem().Delete(file.View().Data(), file.View().ByteCount()));
    REQUIRE(bench.assets.Open(bench.env) && bench.StartEdits(bench.edits));
    AnimationCompositionEdits& edits = bench.edits;
    CHECK(bench.HasOnly(AnimationCompositionIssue::Parent));
    CHECK(edits.IsChild() && edits.Parent().IsNull() && edits.ParentAsset() == FixedId(BaseId));
    CHECK(edits.Draft().TrackCount() == 0 && !edits.CanEdit() && !edits.CanSubstitute());
}

} // namespace rocks::editor::animation_composition_child_edits_tests

#endif // ROCKS_WITH_EDITOR_DATA
