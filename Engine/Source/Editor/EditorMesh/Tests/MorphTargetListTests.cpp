#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Morphs/MorphTargetEdits.h"
#include "../Private/Morphs/MorphTargetRenameDialog.h"
#include "MorphTargetTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextOverflow.h>

// Morph Target Previewer 탭의 화면 시험이다(Docs/Design/MeshEditor 17.10절 MX9f1 1·3·4, MX9f2).
namespace morph_target_list_tests_file {

using namespace morph_target_test;

namespace {

constexpr StringView NotDrawn = "Save the mesh to preview this morph target.";

bool IsAutomatic(MorphTargetRow& row) noexcept {
    return row.Automatic()->GetState() == ui::CheckState::Checked;
}

ui::PointerEventType constexpr Down = ui::PointerEventType::Down;
ui::PointerEventType constexpr Moved = ui::PointerEventType::Move;
ui::PointerEventType constexpr Up = ui::PointerEventType::Up;

// 이름을 묻는 대화상자까지 받는 자리다.
struct RenameBench : MorphBench {
    RenameBench() noexcept
        : dialogApp(morphs.assets.scene.allocator),
          modals(SharedPtr<CountingModals>::TryMake(morphs.assets.scene.allocator, dialogApp)) {
        ready = ready && modals && app.SetModalWindowService(modals.Value()) &&
                dialogApp.SetModalWindowService(modals.Value());
    }

    ~RenameBench() noexcept {
        tools.Release();
        dialogApp.SetRoot({});
        (void)app.SetModalWindowService({});
        (void)dialogApp.SetModalWindowService({});
    }

    // 열린 대화상자에 text를 넣고 Rename을 누른다. 열린 것이 없으면 false다.
    bool Answer(StringView text) noexcept {
        editor::MorphTargetRenameDialog* const dialog = tools.Edits()->Dialog();
        if (dialog == nullptr || !dialog->NameBox()->Editor().SetText(text)) {
            return false;
        }

        const bool pressed = dialog->Dialog()->PressButton(0).IsOk();
        Frames();
        return pressed;
    }

    // 문맥 메뉴의 항목이다(없으면 null).
    ui::MenuRow* Entry(StringView label) noexcept {
        ui::MenuAnchor& menu = *List().ContextMenu();
        return menu.MenuContentRef()
                   ? FindPart<ui::MenuRow>(menu.MenuContentRef().Get(),
                                           [label](const ui::MenuRow& row) noexcept {
                                               return row.LabelText() == label;
                                           })
                   : nullptr;
    }

    ui::Application dialogApp;
    Result<SharedPtr<CountingModals>> modals;
};

} // namespace

// 행은 이름, LOD 0의 상태, 가중치, Auto, 정점 수를 보인다. 저장하지 않은 morph의 칸은 꺼져 있다.
TEST(MorphTargetList_ShowsRows) {
    MorphBench bench;
    REQUIRE(bench.ready && bench.List().Header()->ColumnCount() == 4u);
    MorphTargetRow* const blink = bench.Row("Blink");
    MorphTargetRow* const smile = bench.Row("Smile");
    MorphTargetRow* const frown = bench.Row("Frown");
    REQUIRE(blink != nullptr && smile != nullptr && frown != nullptr);
    CHECK(ShowsAs(blink->NameLabel()->BoundText(), "Blink") &&
          ShowsAs(blink->Suffix()->BoundText(), "(Imported with LOD geometry)") &&
          ShowsAs(blink->Vertices()->BoundText(), "120"));
    // 좁으면 말줄임표로 줄인다.
    CHECK(blink->NameLabel()->GetOverflow() == ui::TextOverflow::End &&
          blink->Suffix()->GetOverflow() == ui::TextOverflow::End);
    CHECK(TipShows(blink->NameLabel(), "This morph target was imported with the LOD geometry.\n"
                                       "LOD 1 was imported with the LOD geometry"));
    CHECK(blink->Weight()->IsEnabled() && blink->Automatic()->IsEnabled() &&
          !blink->Weight()->HasToolTip() && IsAutomatic(*blink) && blink->Weight()->Value() == 0.0);
    CHECK(ShowsAs(smile->Vertices()->BoundText(), "7") &&
          TipShows(smile->NameLabel(), "This morph target was imported with the LOD geometry."));

    CHECK(ShowsAs(frown->Suffix()->BoundText(), "(Empty or invalid Morph Data)") &&
          ShowsAs(frown->Vertices()->BoundText(), "") &&
          TipShows(frown->NameLabel(), "LOD 1 was imported with the LOD geometry"));
    CHECK(!frown->Weight()->IsEnabled() && !frown->Automatic()->IsEnabled() &&
          TipShows(frown->Weight(), NotDrawn) && TipShows(frown->Automatic(), NotDrawn));
    // 저장해서 화면에 오면 켜진다.
    constexpr DrawnMorph drawn[] = {{"Blink", 120}, {"Smile", 7}, {"Frown", 5}};
    auto saved = bench.morphs.Load(drawn, {}, 2);
    REQUIRE(saved);
    bench.tools.ShowMesh(*saved);
    bench.Frames();
    MorphTargetRow* const shown = bench.Row("Frown");
    REQUIRE(shown != nullptr);
    CHECK(shown->Weight()->IsEnabled() && !shown->Weight()->HasToolTip() &&
          ShowsAs(shown->Vertices()->BoundText(), "5"));
}

// 찾기는 이름의 한 부분을 대소문자 없이 찾고, 숨은 행은 고른 것에서 빠진다.
TEST(MorphTargetList_Searches) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView two[] = {"Blink", "Smile"};
    REQUIRE(bench.Pick(two) && bench.Picked("Blink Smile"));
    REQUIRE(bench.List().SetSearchText("  LIN "));
    bench.Frames();
    CHECK(bench.List().RootCount() == 1u && bench.Row("Blink") != nullptr &&
          bench.Row("Smile") == nullptr && bench.Picked("Blink"));
    REQUIRE(bench.List().SetSearchText(""));
    bench.Frames();
    CHECK(bench.List().RootCount() == 3u && bench.Picked("Blink"));
    REQUIRE(bench.List().SetSearchText("nothing"));
    bench.Frames();
    CHECK(bench.List().RootCount() == 0u);
}

// 문서가 바뀌어 목록을 다시 지어도 고른 것은 이름으로 남는다.
TEST(MorphTargetList_KeepsSelectionAcrossEdits) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView two[] = {"Smile", "Frown"};
    REQUIRE(bench.Pick(two) && bench.Picked("Smile Frown"));
    REQUIRE(bench.morphs.Delete("Morph-Smile"));
    bench.Frames();
    CHECK(bench.List().RootCount() == 2u && bench.Row("Smile") == nullptr && bench.Picked("Frown"));
    REQUIRE(bench.morphs.assets.Undo());
    bench.Frames();
    CHECK(bench.List().RootCount() == 3u && bench.Row("Smile") != nullptr && bench.Picked("Frown"));
}

// 끄는 동안에는 그 행만 바뀌고, 놓으면 고른 것 모두에 쓴다. 화면에 없는 morph는 건너뛴다.
TEST(MorphTargetList_DragWritesSelectionOnRelease) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView all[] = {"Blink", "Smile", "Frown"};
    REQUIRE(bench.Pick(all));
    ui::SpinBox& weight = *bench.Row("Blink")->Weight();
    const uint32 redraws = bench.redraws;
    bench.Send(Down, MorphBench::PointOf(weight));
    bench.Send(Moved, MorphBench::PointOf(weight, 10.0f));
    REQUIRE(weight.IsDragging());
    bench.Send(Moved, MorphBench::PointOf(weight, 40.0f));
    const Optional<float> dragged = bench.Weight("Blink");
    REQUIRE(dragged.HasValue() && dragged.Value() > 0.0f && dragged.Value() <= 1.0f);
    CHECK(!bench.Weight("Smile").HasValue() && !IsAutomatic(*bench.Row("Blink")) &&
          bench.redraws > redraws);
    bench.Send(Up, MorphBench::PointOf(weight, 40.0f));
    bench.Frames();
    CHECK(bench.Weight("Blink") == dragged && bench.Weight("Smile") == dragged &&
          !bench.Weight("Frown").HasValue());
    CHECK(math::Abs(bench.Row("Smile")->Weight()->Value() - static_cast<double>(dragged.Value())) <
          1e-4);

    // 고르지 않은 행은 그 행만 쓴다.
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.Pick(one));
    bench.Send(Down, MorphBench::PointOf(weight));
    bench.Send(Moved, MorphBench::PointOf(weight, -10.0f));
    bench.Send(Moved, MorphBench::PointOf(weight, -70.0f));
    bench.Send(Up, MorphBench::PointOf(weight, -70.0f));
    bench.Frames();
    CHECK(bench.Weight("Blink") != dragged && bench.Weight("Smile") == dragged);
}

// 끌어서 앞의 값에 놓아도 확정이다. 고른 것 모두에 쓰고 Auto를 끈다.
TEST(MorphTargetList_ReleaseAtTheStartCommits) {
    MorphBench bench;
    REQUIRE(bench.ready);
    const Name blink = bench.morphs.Of("Blink");
    const Name smile = bench.morphs.Of("Smile");
    bench.State().SetWeight(Span<const Name>(&blink, 1), 1.0f);
    bench.State().SetWeight(Span<const Name>(&smile, 1), 0.25f);
    constexpr StringView two[] = {"Blink", "Smile"};
    REQUIRE(bench.Pick(two));
    ui::SpinBox& weight = *bench.Row("Blink")->Weight();
    // 끄는 범위의 끝이라 값이 그대로다.
    bench.Send(Down, MorphBench::PointOf(weight));
    bench.Send(Moved, MorphBench::PointOf(weight, 10.0f));
    bench.Send(Moved, MorphBench::PointOf(weight, 60.0f));
    REQUIRE(weight.IsDragging() && weight.Value() == 1.0);
    CHECK(bench.Weight("Smile") == Optional<float>(0.25f));
    bench.Send(Up, MorphBench::PointOf(weight, 60.0f));
    bench.Frames();
    CHECK(bench.Weight("Blink") == Optional<float>(1.0f) &&
          bench.Weight("Smile") == Optional<float>(1.0f));

    bench.State().ClearWeights();
    bench.Frames();
    bench.Send(Down, MorphBench::PointOf(weight));
    bench.Send(Moved, MorphBench::PointOf(weight, 10.0f));
    REQUIRE(weight.IsDragging());
    bench.Send(Up, MorphBench::PointOf(weight, 10.0f));
    bench.Frames();
    CHECK(bench.Weight("Blink") == Optional<float>(0.0f) &&
          bench.Weight("Smile") == Optional<float>(0.0f) && !IsAutomatic(*bench.Row("Blink")));
}

// Esc로 그만둔 끌기는 앞의 값으로, Auto였으면 Auto로 되돌린다.
TEST(MorphTargetList_CancelledDragRestores) {
    MorphBench bench;
    REQUIRE(bench.ready);
    const Name blink = bench.morphs.Of("Blink");
    for (const bool automatic : {true, false}) {
        if (!automatic) {
            bench.State().SetWeight(Span<const Name>(&blink, 1), 0.5f);
            bench.Frames();
        }

        const Optional<float> before = bench.Weight("Blink");
        ui::SpinBox& weight = *bench.Row("Blink")->Weight();
        bench.Send(Down, MorphBench::PointOf(weight));
        bench.Send(Moved, MorphBench::PointOf(weight, -10.0f));
        bench.Send(Moved, MorphBench::PointOf(weight, -50.0f));
        REQUIRE(weight.IsDragging());
        CHECK(bench.Weight("Blink") != before);
        bench.Key(input::Key::Escape);
        CHECK(!weight.IsDragging() && bench.Weight("Blink") == before &&
              IsAutomatic(*bench.Row("Blink")) == automatic);
        bench.Send(Up, MorphBench::PointOf(weight, -50.0f));
        bench.Frames();
        CHECK(bench.Weight("Blink") == before);
    }
}

// 친 값은 상한까지 되고 고른 것 모두에 쓴다. 칸을 지나가기만 하면 Auto가 남는다.
TEST(MorphTargetList_TypesWeights) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView two[] = {"Blink", "Smile"};
    REQUIRE(bench.Pick(two));
    ui::SpinBox& weight = *bench.Row("Blink")->Weight();
    bench.Click(weight);
    REQUIRE(weight.IsEditing());
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.tools.Tab()->Panel()->Search()));
    bench.Frames();
    CHECK(!weight.IsEditing() && !bench.Weight("Blink").HasValue() &&
          IsAutomatic(*bench.Row("Blink")));

    // 치는 중의 휠은 그 행만 바로 바꾸고, 초점이 나가면 고른 것 모두에 쓴다.
    REQUIRE(bench.Pick(two));
    bench.Click(weight);
    REQUIRE(weight.IsEditing());
    ui::PointerEvent wheel{.type = ui::PointerEventType::Wheel,
                           .position = MorphBench::PointOf(weight)};
    wheel.wheel = 1.0f;
    CHECK(bench.app.RoutePointer(wheel));
    const Optional<float> turned = bench.Weight("Blink");
    CHECK(turned.HasValue() && turned.Value() > 0.0f && !bench.Weight("Smile").HasValue());
    REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.tools.Tab()->Panel()->Search()));
    bench.Frames();
    CHECK(bench.Weight("Blink") == turned && bench.Weight("Smile") == turned);

    // Esc는 휠을 돌리기 전으로 되돌린다. 고른 다른 morph는 그대로이고, Auto였으면 Auto로 간다.
    for (const bool automatic : {false, true}) {
        const Name blink = bench.morphs.Of("Blink");
        bench.State().SetAutomatic(Span<const Name>(&blink, 1), automatic);
        bench.Frames();
        const Optional<float> before = bench.Weight("Blink");
        REQUIRE(bench.Pick(two) && before.HasValue() != automatic);
        bench.Click(weight);
        REQUIRE(weight.IsEditing() && bench.app.RoutePointer(wheel));
        CHECK(bench.Weight("Blink") != before);
        bench.Key(input::Key::Escape);
        CHECK(bench.Weight("Blink") == before);
        REQUIRE(bench.app.SetFocus(SectionTestUser, *bench.tools.Tab()->Panel()->Search()));
        bench.Frames();
        CHECK(bench.Weight("Blink") == before && bench.Weight("Smile") == turned &&
              IsAutomatic(*bench.Row("Blink")) == automatic);
    }

    REQUIRE(bench.Pick(two));
    bench.Click(weight);
    REQUIRE(weight.IsEditing() && weight.Editor() != nullptr);
    weight.Editor()->SelectAllText();
    for (const char letter : StringView("1.5")) {
        CHECK(bench.app.RouteKey(SectionTestUser,
                                 input::InputEvent::Text(static_cast<uint32>(letter))));
    }

    bench.Key(input::Key::Enter);
    CHECK(bench.Weight("Blink") == Optional<float>(1.5f) &&
          bench.Weight("Smile") == Optional<float>(1.5f));
    CHECK(bench.Row("Smile")->Weight()->Value() == 1.5);
}

// Auto를 끄면 0으로 덮어쓰고, 켜면 되돌린다. 고른 행이면 고른 것 모두가 따른다.
TEST(MorphTargetList_TogglesAutomatic) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView all[] = {"Blink", "Smile", "Frown"};
    REQUIRE(bench.Pick(all));
    bench.Click(*bench.Row("Smile")->Automatic());
    CHECK(bench.Weight("Blink") == Optional<float>(0.0f) &&
          bench.Weight("Smile") == Optional<float>(0.0f) && !bench.Weight("Frown").HasValue());
    CHECK(!IsAutomatic(*bench.Row("Blink")) && !IsAutomatic(*bench.Row("Smile")));
    constexpr StringView one[] = {"Smile"};
    REQUIRE(bench.Pick(one));
    bench.Click(*bench.Row("Blink")->Automatic());
    CHECK(!bench.Weight("Blink").HasValue() && bench.Weight("Smile").HasValue() &&
          IsAutomatic(*bench.Row("Blink")));
}

// 오른쪽 클릭은 고르지 않은 행이면 그것만 고르고, 메뉴가 이름을 줄마다 복사한다.
TEST(MorphTargetList_CopiesNames) {
    MorphBench bench;
    REQUIRE(bench.ready);
    constexpr StringView two[] = {"Blink", "Smile"};
    REQUIRE(bench.Pick(two));
    const auto copy = [&]() noexcept {
        ui::MenuAnchor& menu = *bench.List().ContextMenu();
        REQUIRE(menu.IsOpen() && menu.MenuContentRef());
        ui::MenuRow* const entry =
            FindPart<ui::MenuRow>(menu.MenuContentRef().Get(), [](const ui::MenuRow& row) noexcept {
                return row.LabelText() == StringView("Copy Names");
            });
        REQUIRE(entry != nullptr);
        CHECK(TipShows(entry, "Copy the names of selected morph targets to clipboard"));
        entry->Invoke();
        bench.Frames();
    };
    bench.Click(*bench.Row("Smile")->NameLabel(), input::MouseButton::Right);
    CHECK(bench.Picked("Blink Smile"));
    copy();
    CHECK(TestClipboard().View() == StringView("Blink\r\nSmile\r\n"));
    bench.Click(*bench.Row("Frown")->NameLabel(), input::MouseButton::Right);
    CHECK(bench.Picked("Frown"));
    copy();
    CHECK(TestClipboard().View() == StringView("Frown\r\n"));
}

// Rename과 F2는 고른 것마다 이름을 묻고, 고른 것은 새 이름을 따른다. 찾기에 걸리지 않는 새 이름은
// 고르지 않는다.
TEST(MorphTargetList_RenamesSelected) {
    RenameBench bench;
    REQUIRE(bench.ready);
    constexpr StringView two[] = {"Blink", "Smile"};
    REQUIRE(bench.Pick(two));
    bench.Click(*bench.Row("Smile")->NameLabel(), input::MouseButton::Right);
    ui::MenuRow* const entry = bench.Entry("Rename");
    REQUIRE(entry != nullptr);
    CHECK(entry->IsEnabled() && TipShows(entry, "Rename the selected morph targets"));
    entry->Invoke();
    bench.Frames();
    REQUIRE(bench.Answer("Wink") && bench.Picked("Smile Wink"));
    REQUIRE(bench.Answer("Grin") && bench.Picked("Grin Wink"));
    CHECK(bench.modals.Value()->opens == 2u && bench.List().RootCount() == 3u);
    // 저장하지 않은 이름은 화면의 메시에 없다.
    CHECK(!bench.Row("Wink")->Weight()->IsEnabled());

    bench.Click(*bench.Row("Frown")->NameLabel());
    REQUIRE(bench.Picked("Frown") && bench.List().SetSearchText("frown"));
    bench.Frames();
    bench.Key(input::Key::F2);
    REQUIRE(bench.Answer("Pout"));
    CHECK(bench.List().RootCount() == 0u && bench.Picked("") &&
          bench.List().List()->SelectedKeys().IsEmpty());
    // 고른 것이 없으면 F2는 아무것도 하지 않는다.
    bench.Key(input::Key::F2);
    CHECK(bench.modals.Value()->opens == 3u);
    REQUIRE(bench.List().SetSearchText(""));
    bench.Frames();
    CHECK(bench.Row("Pout") != nullptr && bench.Row("Frown") == nullptr);
}

// 대소문자만 바꾸면 같은 행이 새 글을 보이고 고른 채로 있다.
TEST(MorphTargetList_RenamesCaseOnly) {
    RenameBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.Row("Smile")->NameLabel());
    bench.Key(input::Key::F2);
    REQUIRE(bench.Answer("SMILE"));
    REQUIRE(bench.Row("Smile") != nullptr);
    CHECK(bench.Picked("SMILE") && ShowsAs(bench.Row("Smile")->NameLabel()->BoundText(), "SMILE"));
}

// Delete 메뉴와 키는 고른 것을 모두 지우는 실행 취소 하나다. 가중치를 치는 동안의 Delete는 글의
// 것이다.
TEST(MorphTargetList_DeletesSelected) {
    RenameBench bench;
    REQUIRE(bench.ready);
    editor::TransactionHistory& history = bench.morphs.assets.scene.bodyDoc->History();
    const usize records = history.UndoCount();
    constexpr StringView two[] = {"Blink", "Frown"};
    REQUIRE(bench.Pick(two));
    ui::SpinBox& weight = *bench.Row("Blink")->Weight();
    bench.Click(weight);
    REQUIRE(weight.IsEditing());
    bench.Key(input::Key::Delete);
    bench.Key(input::Key::Delete);
    bench.Key(input::Key::F2);
    CHECK(bench.List().RootCount() == 3u && history.UndoCount() == records &&
          bench.modals.Value()->opens == 0u);
    bench.Key(input::Key::Escape);

    bench.Click(*bench.Row("Frown")->NameLabel());
    REQUIRE(bench.Picked("Frown"));
    bench.Key(input::Key::Delete);
    CHECK(bench.List().RootCount() == 2u && history.UndoCount() == records + 1u &&
          bench.Picked(""));
    REQUIRE(bench.morphs.assets.Undo());
    bench.Frames();

    REQUIRE(bench.Pick(two));
    bench.Click(*bench.Row("Blink")->NameLabel(), input::MouseButton::Right);
    ui::MenuRow* const entry = bench.Entry("Delete");
    REQUIRE(entry != nullptr);
    CHECK(entry->IsEnabled() && TipShows(entry, "Deletes the selected morph targets."));
    entry->Invoke();
    bench.Frames();
    CHECK(bench.List().RootCount() == 1u && bench.Row("Smile") != nullptr &&
          history.UndoCount() == records + 1u);
}

// 고칠 수 없는 메시에서는 이름 복사만 켜져 있고 키도 듣지 않는다.
TEST(MorphTargetList_ReadOnlyKeepsCopy) {
    RenameBench bench;
    REQUIRE(bench.ready);
    Scene& scene = bench.morphs.assets.scene;
    EditorPackageSet& packages = scene.assets.session.Packages();
    const auto outermost = packages.Registry().GetOutermost(packages.Access(), scene.body);
    REQUIRE(outermost);
    const EditorPackageInfo* const info = packages.FindByPackage(outermost.Value());
    REQUIRE(info != nullptr && packages.MarkWriteProtected(info->id));
    bench.Click(*bench.Row("Smile")->NameLabel());
    bench.Key(input::Key::Delete);
    bench.Key(input::Key::F2);
    CHECK(bench.List().RootCount() == 3u && bench.modals.Value()->opens == 0u);
    bench.Click(*bench.Row("Smile")->NameLabel(), input::MouseButton::Right);
    ui::MenuRow* const rename = bench.Entry("Rename");
    ui::MenuRow* const remove = bench.Entry("Delete");
    ui::MenuRow* const copy = bench.Entry("Copy Names");
    REQUIRE(rename != nullptr && remove != nullptr && copy != nullptr);
    CHECK(!rename->IsEnabled() && !remove->IsEnabled() && copy->IsEnabled());
}

} // namespace morph_target_list_tests_file

#endif
