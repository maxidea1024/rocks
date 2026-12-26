#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveInfoTestSupport.h"
#include "MeshPreviewTestSupport.h"

#include <EditorMesh/MeshEditorIds.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>

// 고른 커브의 Details 시험이다(Docs/Design/MeshEditor 17.11절 MX9g2 7).
namespace curve_details_panel_tests_file {

using namespace curve_info_test;
using mesh_preview_test::PreviewWindow;

namespace {

constexpr StringView Multiple = "Multiple Values";
const uint64 BonesKey = CurveInfoRows::KeyOf(CurveInfoField::Bones);
const uint64 LodKey = CurveInfoRows::KeyOf(CurveInfoField::MaxLod);

struct DetailsBench : CurveBench {
    // names를 고르고 연결 본의 행을 편다.
    bool Show(Span<const StringView> names) noexcept {
        Array<Name> picked(curves.assets.scene.allocator);
        for (const StringView name : names) {
            CHECK(picked.TryPushBack(curves.Of(name)));
        }

        State().Select(Move(picked));
        Frames();
        const bool shown =
            Details().CurvePanel()->IsGridShown() && Rows().Curves().Size() == names.Size();
        return shown && (Rows().ChildCount(BonesKey) == 0 || Expand());
    }

    // 고른 것을 비웠다가 names를 다시 고른다.
    bool ShowAgain(Span<const StringView> names) noexcept {
        State().Select(Array<Name>(curves.assets.scene.allocator));
        Frames();
        return Show(names);
    }

    bool Expand() noexcept {
        const bool expanded = Details().CurvePanel()->Grid()->SetExpanded(BonesKey, true).IsOk();
        Frames();
        return expanded;
    }

    // 연결 본 칸이 보이는 글이 text인지다.
    bool BoneShows(uint32 index, StringView text) noexcept {
        const SharedPtr<ui::ComboButton> button = Rows().BoneButton(index);
        return button && FindText(button.Get(), text) != nullptr;
    }

    // Max LOD 칸에 text를 치고 Enter를 누른다.
    void TypeLod(StringView text) noexcept {
        const SharedPtr<ui::NumericEntryBox> box = Rows().MaxLodBox();
        REQUIRE(box);
        const bool spins = box->Value().HasValue();
        Click(spins ? static_cast<const ui::Element&>(*box->Spin())
                    : static_cast<const ui::Element&>(*box->TextBox()));
        Key(input::Key::A, input::Key::LeftControl);
        Type(text);
        Key(input::Key::Enter);
    }
};

} // namespace

// 고른 커브의 이름, 연결 본, Max LOD다. 스켈레톤에 없는 본의 이름도 보인다.
TEST(CurveDetails_ShowsOne) {
    DetailsBench bench;
    REQUIRE(bench.ready && !bench.Details().CurvePanel()->IsGridShown());
    constexpr StringView one[] = {"Glow"};
    REQUIRE(bench.Show(one));
    CHECK(bench.Rows().NameBox()->Editor().GetText() == StringView("Glow") &&
          bench.Rows().NameBox()->Editor().IsReadOnly());
    CHECK(bench.Describe(BonesKey).arrayCount == 1u && bench.BoneShows(0, "Missing"));
    CHECK(bench.Rows().MaxLodBox()->Value() == Optional<double>(255.0) &&
          !bench.Describe(LodKey).differsFromDefault);
    bench.State().Select(Array<Name>(bench.curves.assets.scene.allocator));
    bench.Frames();
    CHECK(!bench.Details().CurvePanel()->IsGridShown());
}

// 배열의 다섯 동작이 저마다 실행 취소 하나다.
TEST(CurveDetails_EditsBones) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one) && bench.BoneShows(0, "hand"));
    const usize records = bench.curves.Records();
    CurveInfoRows& rows = bench.Rows();
    bench.Click(*bench.Details().CurvePanel()->Grid()->ArrayAddButton(BonesKey));
    CHECK(rows.ChildCount(BonesKey) == 2u && bench.BoneShows(1, "None"));
    REQUIRE(rows.CanArrayInsert(CurveInfoRows::BoneKey(0)) &&
            rows.CanArrayDuplicate(CurveInfoRows::BoneKey(0)));
    rows.OnArrayDuplicate(CurveInfoRows::BoneKey(0));
    bench.Frames();
    CHECK(bench.BoneShows(0, "hand") && bench.BoneShows(1, "hand") && bench.BoneShows(2, "None"));
    rows.OnArrayInsert(CurveInfoRows::BoneKey(0));
    bench.Frames();
    CHECK(bench.BoneShows(0, "None") && bench.BoneShows(1, "hand"));
    rows.OnArrayDelete(CurveInfoRows::BoneKey(0));
    bench.Frames();
    CHECK(rows.ChildCount(BonesKey) == 3u && bench.BoneShows(0, "hand") &&
          bench.curves.Records() == records + 4u);
    rows.OnArrayClear(BonesKey);
    bench.Frames();
    CHECK(rows.ChildCount(BonesKey) == 0u && bench.Curve("Smile").info.linkedBones.IsEmpty() &&
          bench.curves.Records() == records + 5u);
}

// 본은 스켈레톤의 트리에서 고른다. 누르면 메뉴가 닫히고 한 번 쓴다.
TEST(CurveDetails_PicksBone) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one));
    const usize records = bench.curves.Records();
    const SharedPtr<ui::ComboButton> button = bench.Rows().BoneButton(0);
    CHECK(TipShows(button.Get(), "Bone: hand\n\nClick to choose a different bone"));
    bench.Click(*button);
    REQUIRE(button->IsOpen());
    auto* const picker = FindPart<editor::SkeletonBonePicker>(
        button->MenuContentRef().Get(),
        [](const editor::SkeletonBonePicker&) noexcept { return true; });
    REQUIRE(picker != nullptr && picker->FindRow("tail") != nullptr);
    bench.Click(*picker->FindRow("tail"));
    CHECK(!button->IsOpen() && bench.BoneShows(0, "tail") &&
          bench.Curve("Smile").info.linkedBones[0] == bench.curves.Of("tail") &&
          bench.curves.Records() == records + 1u);
}

// 여럿이면 다른 값은 "Multiple Values"이고, 고친 값은 모두에 쓴다. 본의 수가 다르면 배열이 꺼진다.
TEST(CurveDetails_ShowsMany) {
    DetailsBench bench;
    constexpr StringView linked[] = {"Smile", "Glow"};
    REQUIRE(bench.ready && bench.Show(linked));
    CHECK(bench.Rows().NameBox()->Editor().GetText().IsEmpty() &&
          ShowsAs(bench.Rows().NameBox()->Editor().HintText(), Multiple));
    CHECK(bench.Describe(BonesKey).arrayCount == 1u && !bench.Describe(BonesKey).undetermined &&
          bench.BoneShows(0, Multiple) && !bench.Rows().MaxLodBox()->Value().HasValue() &&
          bench.Describe(LodKey).undetermined);
    const usize records = bench.curves.Records();
    bench.TypeLod("3");
    CHECK(bench.Curve("Smile").info.maxLod == 3u && bench.Curve("Glow").info.maxLod == 3u &&
          bench.curves.Records() == records + 1u &&
          bench.Rows().MaxLodBox()->Value() == Optional<double>(3.0));
    bench.Rows().OnResetToDefault(LodKey);
    bench.Frames();
    CHECK(bench.Curve("Smile").info.maxLod == 255u && bench.Curve("Glow").info.maxLod == 255u &&
          bench.curves.Records() == records + 2u);

    constexpr StringView uneven[] = {"Smile", "Speed"};
    REQUIRE(bench.Show(uneven));
    const ui::PropertyGridItem header = bench.Describe(BonesKey);
    CHECK(header.undetermined && header.readOnly && bench.Rows().ChildCount(BonesKey) == 0u);
}

// 값을 치다가 다른 커브를 누르면 앞의 커브에 쓴다.
TEST(CurveDetails_LateCommitWritesTheOldCurve) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one));
    bench.Click(*bench.Rows().MaxLodBox()->Spin());
    bench.Key(input::Key::A, input::Key::LeftControl);
    bench.Type("7");
    REQUIRE(bench.ClickRow("Speed"));
    CHECK(PicksCurves(bench.State(), "Speed") && bench.Curve("Smile").info.maxLod == 7u &&
          bench.Curve("Speed").info.maxLod == 255u &&
          bench.Rows().MaxLodBox()->Value() == Optional<double>(255.0));
}

// Details는 마지막에 고른 쪽을 보인다. 이미 고른 커브를 다시 눌러도 돌아온다. 놓은 쪽은 앞으로 오지
// 않는다.
TEST(CurveDetails_FollowsTheLastPick) {
    DetailsBench bench;
    REQUIRE(bench.ready && !bench.Details().ShowsCurves() && bench.ClickRow("Smile"));
    CHECK(bench.Details().ShowsCurves() &&
          bench.Details().CurvePanel()->GetVisibility() == ui::Visibility::Visible &&
          bench.Details().Panel()->GetVisibility() == ui::Visibility::Collapsed);
    editor::SkeletonSelection& sockets = bench.skeleton.State()->Selection();
    const SkeletonItemRef grip = bench.curves.assets.Ref(SkeletonItemKind::MeshSocket, "Grip");
    REQUIRE(sockets.SelectOne(grip));
    bench.Frames();
    CHECK(!bench.Details().ShowsCurves() && bench.Details().Panel()->IsGridShown());
    REQUIRE(bench.ClickRow("Smile"));
    CHECK(bench.Details().ShowsCurves());
    REQUIRE(sockets.SelectOne(grip));
    CHECK(!bench.Details().ShowsCurves());
    bench.State().Select(Array<Name>(bench.curves.assets.scene.allocator));
    CHECK(!bench.Details().ShowsCurves());
    REQUIRE(bench.ClickRow("Smile"));
    sockets.Clear();
    CHECK(bench.Details().ShowsCurves());
}

// 연결 본의 편집을 되돌리고 다시 하면 보이는 행도 따라간다.
TEST(CurveDetails_FollowsUndo) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one));
    bench.Rows().OnArrayDuplicate(CurveInfoRows::BoneKey(0));
    bench.Frames();
    REQUIRE(bench.Rows().ChildCount(BonesKey) == 2u && bench.curves.assets.Undo());
    bench.Frames();
    CHECK(bench.Rows().ChildCount(BonesKey) == 1u && bench.BoneShows(0, "hand"));
    REQUIRE(bench.curves.assets.Redo());
    bench.Frames();
    CHECK(bench.Rows().ChildCount(BonesKey) == 2u && bench.BoneShows(1, "hand"));
}

// 값을 치는 동안 Details가 소켓 쪽으로 바뀌어도 친 값은 앞의 커브에 쓴다.
TEST(CurveDetails_CommitsWhenTheSideChanges) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one));
    bench.Click(*bench.Rows().MaxLodBox()->Spin());
    bench.Key(input::Key::A, input::Key::LeftControl);
    bench.Type("7");
    REQUIRE(bench.skeleton.State()->Selection().SelectOne(
        bench.curves.assets.Ref(SkeletonItemKind::MeshSocket, "Grip")));
    bench.Frames();
    CHECK(!bench.Details().ShowsCurves() && bench.Curve("Smile").info.maxLod == 7u);
}

// 다시 지을 것이 남은 채로 놓아도 된다.
TEST(CurveDetails_ReleasesWithARefreshPending) {
    DetailsBench bench;
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.ready && bench.Show(one));
    const auto content = bench.skeleton.DetailsTab()->Content();
    REQUIRE(content);
    bench.Rows().OnArrayDuplicate(CurveInfoRows::BoneKey(0));
    bench.skeleton.Release();
    bench.tools.Release();
    bench.Frames();
}

// 고칠 수 없는 창에서는 칸이 꺼진다.
TEST(CurveDetails_ReadOnly) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    bench.curves.assets.scene.bodyDoc->SetReadOnly(true);
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.Show(one));
    CHECK(!bench.Describe(BonesKey).enabled && !bench.Describe(LodKey).enabled &&
          !bench.Rows().CanArrayInsert(CurveInfoRows::BoneKey(0)));
    bench.Click(*bench.Rows().BoneButton(0));
    CHECK(!bench.Rows().BoneButton(0)->IsOpen());

    // 다시 고르면 바뀐 상태를 따른다.
    bench.curves.assets.scene.bodyDoc->SetReadOnly(false);
    REQUIRE(bench.ShowAgain(one));
    CHECK(bench.Describe(BonesKey).enabled && bench.Describe(LodKey).enabled);
    bench.Click(*bench.Rows().BoneButton(0));
    CHECK(bench.Rows().BoneButton(0)->IsOpen());
    bench.Rows().BoneButton(0)->Close();
    bench.Frames();
    bench.curves.assets.scene.bodyDoc->SetReadOnly(true);
    REQUIRE(bench.ShowAgain(one));
    CHECK(!bench.Describe(LodKey).enabled);
    bench.Click(*bench.Rows().BoneButton(0));
    CHECK(!bench.Rows().BoneButton(0)->IsOpen());
    bench.curves.assets.scene.bodyDoc->SetReadOnly(false);
}

// 스킨 메시 창에만 Anim Curves 탭이 있고 Skeleton Tree의 뒤쪽에 열려 있다.
TEST(CurveInfoTab_InTheWindow) {
    CurveScene curves;
    REQUIRE(curves.ready);
    Scene& scene = curves.assets.scene;
    PreviewWindow fixed(scene, MeshEditorKind::Static, nullptr);
    REQUIRE(fixed.window);
    CHECK(fixed.window->Curves() == nullptr);
    PreviewWindow bench(scene, MeshEditorKind::Skeletal, nullptr);
    REQUIRE(bench.window && bench.window->Curves() != nullptr);
    ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(editor::SkeletalMeshEditorAnimCurvesTab) &&
          !docks.IsActive(editor::SkeletalMeshEditorAnimCurvesTab) &&
          docks.IsActive(editor::SkeletalMeshEditorSkeletonTreeTab));
    REQUIRE(docks.ActivateTab(editor::SkeletalMeshEditorAnimCurvesTab) &&
            docks.ActivateTab(editor::SkeletalMeshEditorDetailsTab));
    CHECK(bench.window->Curves()->Tab()->Content() &&
          bench.window->Skeleton()->DetailsTab()->Content() &&
          bench.window->Skeleton()->DetailsTab()->CurvePanel() != nullptr);
    CHECK(ListsCurves(*bench.window->Curves()->State(), "Blink Glow Smile Speed"));
    bench.window->Release();
    CHECK(bench.window->Curves() == nullptr);
}

} // namespace curve_details_panel_tests_file

#endif
