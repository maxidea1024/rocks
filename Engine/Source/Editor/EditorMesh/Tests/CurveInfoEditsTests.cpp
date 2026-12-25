#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveInfoTestSupport.h"

#include <TestSupport/Test.h>

// 커브 정보의 상태와 편집 시험이다(Docs/Design/MeshEditor 17.11절 MX9g2 2·4–6·8).
namespace curve_info_edits_tests_file {

using namespace curve_info_test;

namespace {

constexpr StringView AllCurves = "Blink Glow Smile Speed";

// 화면 없이 상태와 편집만 쓴다.
struct EditsBench {
    EditsBench() noexcept : tools(curves.assets.scene.allocator) {
        ready = curves.ready && TestClipboard().TryAssign("") &&
                tools.Start(curves.ToolArgs(nullptr)).IsOk();
    }

    CurveInfoState& State() noexcept {
        return *tools.State();
    }

    CurveInfoEdits& Edits() noexcept {
        return *tools.Edits();
    }

    const SkeletonCurveInfo& Info(StringView name) noexcept {
        const CurveInfoItem* const item = State().Find(curves.Of(name));
        CHECK(item != nullptr);
        return item->info;
    }

    // 연결 본을 공백으로 이은 글이다.
    bool Bones(StringView curve, StringView expected) noexcept {
        String text(curves.assets.scene.allocator);
        for (const Name bone : Info(curve).linkedBones) {
            String name(curves.assets.scene.allocator);
            CHECK(Edits().CopyNameText(bone, name) && (text.IsEmpty() || text.TryAppend(" ")) &&
                  text.TryAppend(name.View()));
        }

        return text.View() == expected;
    }

    bool Refuses(Name curve, StringView typed, StringView why) noexcept {
        return ShowsAs(Edits().NameProblem(curve, typed), why);
    }

    CurveScene curves;
    MeshCurveTools tools;
    bool ready = false;
};

} // namespace

// 이름 차례이고, 겹친 이름은 앞의 것만 보인다. 없어진 커브는 고른 것에서 빠진다.
TEST(CurveInfoState_SortsAndKeepsPicks) {
    EditsBench bench;
    REQUIRE(bench.ready);
    CHECK(ListsCurves(bench.State(), AllCurves) && bench.Info("Smile").isMorphTarget &&
          !bench.Info("Smile").isMaterial);
    uint32 changes = 0;
    uint32 picks = 0;
    REQUIRE(bench.State().OnCurvesChanged().TryAddLambda([&]() noexcept { ++changes; }) &&
            bench.State().OnPicked().TryAddLambda([&]() noexcept { ++picks; }));
    Array<Name> picked(bench.curves.assets.scene.allocator);
    REQUIRE(picked.TryPushBack(bench.curves.Of("Speed")) &&
            picked.TryPushBack(bench.curves.Of("Nothing")) &&
            picked.TryPushBack(bench.curves.Of("Blink")));
    bench.State().Select(Move(picked));
    CHECK(PicksCurves(bench.State(), "Speed Blink") && picks == 1u);

    const Name speed = bench.curves.Of("Speed");
    REQUIRE(bench.Edits().Delete(Span<const Name>(&speed, 1)));
    CHECK(PicksCurves(bench.State(), "Blink") && changes == 1u && picks == 1u);
    REQUIRE(bench.curves.assets.Undo());
    CHECK(ListsCurves(bench.State(), AllCurves) && PicksCurves(bench.State(), "Blink") &&
          changes == 2u);
    // 같은 것을 다시 골라도 알린다.
    REQUIRE(bench.State().SelectOne(bench.curves.Of("Blink")));
    CHECK(picks == 2u);
    bench.State().OnCurvesChanged().Clear();
    bench.State().OnPicked().Clear();
}

// 더하기는 실행 취소 하나이고 더한 것만 고른다. 앞뒤 빈칸은 뗀다. 고칠 때 겹친 이름은 빠진다.
TEST(CurveInfoEdits_Adds) {
    EditsBench bench;
    REQUIRE(bench.ready && bench.curves.Stored() == 5u);
    const usize records = bench.curves.Records();
    REQUIRE(bench.Edits().Add("  Frown "));
    CHECK(ListsCurves(bench.State(), "Blink Frown Glow Smile Speed") &&
          PicksCurves(bench.State(), "Frown") && bench.curves.Records() == records + 1u &&
          bench.curves.Stored() == 5u);
    const SkeletonCurveInfo& added = bench.Info("Frown");
    CHECK(!added.isMorphTarget && !added.isMaterial && added.maxLod == 255u &&
          added.linkedBones.IsEmpty());
    REQUIRE(bench.curves.assets.Undo());
    CHECK(ListsCurves(bench.State(), AllCurves) && bench.State().Selected().IsEmpty() &&
          bench.curves.Stored() == 5u);

    CHECK(bench.Edits().Add("blink").Error() == ErrorCode::InvalidArgument &&
          bench.Edits().Add("").Error() == ErrorCode::InvalidArgument &&
          bench.curves.window.notices == 2u && bench.curves.Records() == records);
}

// 쓸 수 없는 이름에는 까닭이 있다. 자기 이름의 대소문자를 바꾸는 것은 된다.
TEST(CurveInfoEdits_ChecksNames) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.curves.Of("Smile");
    CHECK(bench.Refuses({}, " BLINK ", "The name \"BLINK\" is invalid or already used."));
    CHECK(bench.Refuses(smile, "Blink", "The name \"Blink\" is invalid or already used."));
    CHECK(bench.Refuses({}, "None", "The name \"None\" is invalid or already used."));
    CHECK(bench.Edits().NameProblem(smile, "SMILE").IsEmpty() &&
          bench.Edits().NameProblem({}, "Frown").IsEmpty());
    CHECK(!bench.Edits().NameProblem({}, StringView("a\0b", 3)).IsEmpty());
}

// 이름을 바꾸면 고른 채로 새 자리에 간다. 글이 그대로면 기록하지 않고, 대소문자만 바꾸면 기록한다.
TEST(CurveInfoEdits_Renames) {
    EditsBench bench;
    REQUIRE(bench.ready && bench.State().SelectOne(bench.curves.Of("Smile")));
    const usize records = bench.curves.Records();
    REQUIRE(bench.Edits().Rename(bench.curves.Of("Smile"), " Beam "));
    CHECK(ListsCurves(bench.State(), "Beam Blink Glow Speed") &&
          PicksCurves(bench.State(), "Beam") && bench.curves.Records() == records + 1u &&
          bench.Info("Beam").isMorphTarget && bench.Bones("Beam", "hand"));
    REQUIRE(bench.Edits().Rename(bench.curves.Of("Beam"), "Beam"));
    CHECK(bench.curves.Records() == records + 1u);
    REQUIRE(bench.Edits().Rename(bench.curves.Of("Beam"), "BEAM"));
    CHECK(ListsCurves(bench.State(), "BEAM Blink Glow Speed") &&
          bench.curves.Records() == records + 2u);
    CHECK(bench.Edits().Rename(bench.curves.Of("Nothing"), "A").Error() == ErrorCode::NotFound &&
          bench.Edits().Rename(bench.curves.Of("BEAM"), "Glow").Error() ==
              ErrorCode::InvalidArgument);
}

// 표시와 Max LOD는 실행 취소 하나씩이고, 바뀌는 것이 없으면 기록하지 않는다.
TEST(CurveInfoEdits_SetsValues) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const usize records = bench.curves.Records();
    const Name speed = bench.curves.Of("Speed");
    REQUIRE(bench.Edits().SetFlag(speed, CurveInfoFlag::Material, true) &&
            bench.Edits().SetFlag(speed, CurveInfoFlag::Material, true));
    CHECK(bench.Info("Speed").isMaterial && !bench.Info("Speed").isMorphTarget &&
          bench.curves.Records() == records + 1u);
    const Name both[] = {speed, bench.curves.Of("Smile")};
    REQUIRE(bench.Edits().SetMaxLod(both, 2) && bench.Edits().SetMaxLod(both, 2));
    CHECK(bench.Info("Speed").maxLod == 2u && bench.Info("Smile").maxLod == 2u &&
          bench.curves.Records() == records + 2u);
    const Name missing[] = {speed, bench.curves.Of("Nothing")};
    CHECK(bench.Edits().SetMaxLod(missing, 1).Error() == ErrorCode::NotFound &&
          bench.Info("Speed").maxLod == 2u && bench.curves.Records() == records + 2u);
}

// 연결 본의 여섯 동작이다. 번호가 없는 커브가 있으면 모두 그대로다.
TEST(CurveInfoEdits_LinksBones) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.curves.Of("Smile");
    const Name glow = bench.curves.Of("Glow");
    const Name both[] = {smile, glow};
    CurveInfoEdits& edits = bench.Edits();
    REQUIRE(edits.AddBone(both));
    CHECK(bench.Bones("Smile", "hand None") && bench.Bones("Glow", "Missing None"));
    REQUIRE(edits.SetBone(both, 1, bench.curves.Of("tail")) && edits.InsertBone(both, 1) &&
            edits.DuplicateBone(both, 0));
    CHECK(bench.Bones("Smile", "hand hand None tail") &&
          bench.Bones("Glow", "Missing Missing None tail"));
    REQUIRE(edits.RemoveBone(Span<const Name>(&smile, 1), 2));
    CHECK(bench.Bones("Smile", "hand hand tail"));
    const usize records = bench.curves.Records();
    CHECK(edits.RemoveBone(both, 3).Error() == ErrorCode::InvalidArgument &&
          bench.Bones("Smile", "hand hand tail") &&
          bench.Bones("Glow", "Missing Missing None tail"));
    REQUIRE(edits.SetBone(both, 0, bench.curves.Of("hand")) && edits.ClearBones(both) &&
            edits.ClearBones(both));
    CHECK(bench.Bones("Smile", "") && bench.Bones("Glow", "") &&
          bench.curves.Records() == records + 2u);
}

// 복사한 커브를 붙이면 있는 이름은 덮고 없는 이름은 더한다. 실행 취소 하나다.
TEST(CurveInfoEdits_CopiesAndPastes) {
    EditsBench bench;
    REQUIRE(bench.ready && !bench.Edits().CanPaste() && bench.Edits().CanCopy());
    const Name wanted[] = {bench.curves.Of("Smile"), bench.curves.Of("Glow")};
    REQUIRE(bench.Edits().Copy(wanted) && bench.Edits().CanPaste());
    REQUIRE(bench.Edits().Delete(Span<const Name>(&wanted[1], 1)) &&
            bench.Edits().SetFlag(wanted[0], CurveInfoFlag::MorphTarget, false) &&
            bench.Edits().ClearBones(Span<const Name>(&wanted[0], 1)));
    const usize records = bench.curves.Records();
    REQUIRE(bench.Edits().Paste());
    CHECK(ListsCurves(bench.State(), AllCurves) && PicksCurves(bench.State(), "Glow Smile") &&
          bench.curves.Records() == records + 1u);
    CHECK(bench.Info("Smile").isMorphTarget && bench.Info("Smile").maxLod == 2u &&
          bench.Bones("Smile", "hand") && bench.Bones("Glow", "Missing"));

    // 다른 글이면 아무 일도 없고, 틀린 글이면 알린다.
    REQUIRE(TestClipboard().TryAssign("Smile"));
    CHECK(!bench.Edits().CanPaste() && bench.Edits().Paste());
    REQUIRE(TestClipboard().TryAssign("{\"rocksCurves\":1}"));
    CHECK(bench.Edits().Paste().Error() == ErrorCode::CorruptData &&
          bench.curves.window.notices == 1u && bench.curves.Records() == records + 1u);
    CHECK(bench.Edits().Copy({}).Error() == ErrorCode::InvalidArgument);
}

// 바뀌는 것이 없으면 실행 취소 기록을 남기지 않는다. 붙인 것은 그래도 고른다.
TEST(CurveInfoEdits_SkipsEqualChanges) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const usize records = bench.curves.Records();
    const Name missing = bench.curves.Of("Gone");
    CHECK(bench.Edits().Delete(Span<const Name>(&missing, 1)));
    const Name wanted[] = {bench.curves.Of("Glow"), bench.curves.Of("Smile")};
    REQUIRE(bench.Edits().Copy(wanted) && bench.Edits().Paste());
    CHECK(PicksCurves(bench.State(), "Glow Smile") && bench.curves.Records() == records &&
          bench.curves.window.notices == 0u);
}

// 앞뒤에 빈칸이 있는 이름도 복사한 그대로 붙는다.
TEST(CurveInfoEdits_KeepsBlanksInNames) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.curves.Of("Smile");
    const Name bone = bench.curves.Of(" jaw ");
    REQUIRE(bench.Edits().SetBone(Span<const Name>(&smile, 1), 0, bone) &&
            bench.Edits().Copy(Span<const Name>(&smile, 1)) &&
            bench.Edits().Delete(Span<const Name>(&smile, 1)) && bench.Edits().Paste());
    CHECK(bench.Info("Smile").linkedBones.Size() == 1u &&
          bench.Info("Smile").linkedBones[0] == bone);
}

// 고칠 수 없는 메시에서는 복사만 된다.
TEST(CurveInfoEdits_ReadOnly) {
    EditsBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.curves.Of("Smile");
    REQUIRE(bench.Edits().Copy(Span<const Name>(&smile, 1)));
    bench.curves.assets.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.Edits().CanEdit() && !bench.Edits().CanPaste() && bench.Edits().CanCopy());
    CHECK(bench.Edits().Add("Frown").Error() == ErrorCode::PermissionDenied &&
          bench.Edits().Rename(smile, "Beam").Error() == ErrorCode::PermissionDenied &&
          bench.Edits().Paste().Error() == ErrorCode::PermissionDenied &&
          ListsCurves(bench.State(), AllCurves));
    bench.curves.assets.scene.bodyDoc->SetReadOnly(false);
    CHECK(bench.Edits().CanEdit());
    bench.tools.Release();
}

// 스켈레톤의 커브 정보도 같은 상태와 편집이 고친다.
TEST(CurveInfoEdits_EditsSkeletons) {
    CurveScene scene;
    REQUIRE(scene.ready);
    MeshCurveTools tools(scene.assets.scene.allocator);
    MeshCurveTools::StartArgs args = scene.ToolArgs(nullptr);
    args.owner = scene.assets.skeleton;
    // 메시의 문서는 스켈레톤의 편집을 알리지 않는다.
    CurveInfoState foreign(scene.assets.scene.allocator);
    CHECK(foreign.Start({.document = args.document, .owner = args.owner}).Error() ==
          ErrorCode::InvalidArgument);
    const auto document = scene.assets.scene.editing->OpenDocument(FixedId(BodySkeletonId));
    REQUIRE(document);
    args.document = document.Value();
    REQUIRE(tools.Start(Move(args)));
    CHECK(tools.State()->Curves().IsEmpty());
    REQUIRE(tools.Edits()->Add("Blink") &&
            tools.Edits()->SetFlag(scene.Of("Blink"), CurveInfoFlag::MorphTarget, true));
    CHECK(ListsCurves(*tools.State(), "Blink") && scene.Stored() == 5u);
    CHECK(scene.assets.Change<Skeleton>(scene.assets.skeleton, [](Skeleton& value) noexcept {
        return value.curves.Size() == 1 && value.curves[0].isMorphTarget;
    }));
}

} // namespace curve_info_edits_tests_file

#endif
