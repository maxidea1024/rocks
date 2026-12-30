#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshDetailsLayout.h"
#include "../Private/Preview/MeshPreviewState.h"
#include "MeshDetailsTestSupport.h"

#include <Base/InitializerList.h>
#include <UiFramework/Controls/CheckBox.h>

// 섹션·슬롯 행의 Highlight·Isolate 체크 시험이다(Docs/Design/MeshEditor 13.5절 2): 체크가 창
// 상태를 바꾸고 서로 맞춰짐, 다른 LOD의 섹션, 문서를 고치지 않음, 없어진 섹션·슬롯.
namespace mesh_details_mark_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using editor::MeshPreviewState;
using editor::MeshSectionRef;

namespace {

// 슬롯 행의 이름 칸이다.
SharedPtr<ui::Element> SlotName(Sections& details, uint32 slot) noexcept {
    StringBuilder<> persist(details.allocator);
    CHECK(persist.TryAppendFormat("{}/Material Slots/Element{}", details.type, slot));
    ui::PropertyGridItem item;
    if (!details.Source().Describe(details.view->FindField(persist.View()).Key(), item)) {
        return {};
    }

    auto made = details.Source().MakeNameElement(item, details.allocator);
    return made ? made.Value() : SharedPtr<ui::Element>{};
}

bool IsOn(ui::Element* cell, StringView text) noexcept {
    const ui::CheckBox* check = FindCheck(cell, text);
    CHECK(check != nullptr);
    return check != nullptr && check->GetState() == ui::CheckState::Checked;
}

} // namespace

// 섹션 체크와 슬롯 체크가 같은 창 상태를 본다. 하나를 켜면 묶인 다른 체크가 바로 꺼진다. 문서는
// 바뀌지 않는다.
TEST(MeshDetailsMarks_ChecksShareState) {
    Scene scene;
    REQUIRE(scene.ready);
    for (const MeshEditorKind kind : {MeshEditorKind::Static, MeshEditorKind::Skeletal}) {
        Sections details(scene, kind);
        REQUIRE(details.ready);
        const usize before =
            scene.boxDoc->History().UndoCount() + scene.bodyDoc->History().UndoCount();
        SharedPtr<ui::Element> first = details.NameCell(0, 0);
        SharedPtr<ui::Element> second = details.NameCell(0, 1);
        SharedPtr<ui::Element> slot = SlotName(details, 0);
        REQUIRE(first && second && slot);
        CHECK(FindText(slot.Get(), "Element 0") != nullptr);
        CHECK(TipShows(FindCheck(first.Get(), "Highlight"),
                       "Highlights this section in the viewport"));
        CHECK(TipShows(FindCheck(first.Get(), "Isolate"), "Isolates this section in the viewport"));
        CHECK(TipShows(FindCheck(slot.Get(), "Highlight"),
                       "Highlights this material in the viewport"));
        CHECK(TipShows(FindCheck(slot.Get(), "Isolate"), "Isolates this material in the viewport"));

        Press(*FindCheck(first.Get(), "Highlight"));
        CHECK(details.preview.HighlightedSection() == (MeshSectionRef{0, 0}));
        CHECK(IsOn(first.Get(), "Highlight") && !IsOn(second.Get(), "Highlight"));
        Press(*FindCheck(second.Get(), "Isolate"));
        CHECK(details.preview.IsolatedSection() == (MeshSectionRef{0, 1}));
        CHECK(!IsOn(first.Get(), "Highlight") && IsOn(second.Get(), "Isolate"));
        Press(*FindCheck(slot.Get(), "Isolate"));
        CHECK(details.preview.IsolatedSlot() == 0u);
        CHECK(!IsOn(second.Get(), "Isolate") && IsOn(slot.Get(), "Isolate"));
        Press(*FindCheck(slot.Get(), "Highlight"));
        CHECK(IsOn(slot.Get(), "Highlight") && IsOn(slot.Get(), "Isolate"));
        Press(*FindCheck(slot.Get(), "Isolate"));
        CHECK(details.preview.HighlightedSlot() == 0u);
        CHECK(!details.preview.IsolatedSlot().HasValue());

        // 밖(viewport 클릭)에서 바꿔도 체크가 따라간다.
        details.preview.HighlightSection({0, 1});
        CHECK(IsOn(second.Get(), "Highlight") && !IsOn(slot.Get(), "Highlight"));
        details.preview.ClearMarks();
        CHECK(!IsOn(second.Get(), "Highlight"));
        CHECK(scene.boxDoc->History().UndoCount() + scene.bodyDoc->History().UndoCount() == before);
    }
}

// 다른 LOD의 섹션을 체크하면 미리보기 LOD가 그 LOD다. 다시 지은 행도 값을 보인다.
TEST(MeshDetailsMarks_OtherLodSection) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    details.preview.HighlightSection({0, 0});
    SharedPtr<ui::Element> name = details.NameCell(1, 1);
    REQUIRE(name);
    Press(*FindCheck(name.Get(), "Highlight"));
    CHECK(details.preview.Lod() == 1);
    CHECK(details.preview.HighlightedSection() == (MeshSectionRef{1, 1}));
    CHECK(IsOn(details.NameCell(1, 1).Get(), "Highlight"));
    CHECK(!IsOn(details.NameCell(0, 0).Get(), "Highlight"));
}

// 미리보기가 그리지 못하는 LOD(Minimum LOD 아래)의 섹션 체크는 꺼진다. 슬롯 체크는 그대로다.
TEST(MeshDetailsMarks_DisablesUndrawableLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> first = details.NameCell(0, 0);
    SharedPtr<ui::Element> second = details.NameCell(1, 0);
    SharedPtr<ui::Element> slot = SlotName(details, 0);
    REQUIRE(first && second && slot);
    const auto enabled = [](ui::Element* cell) noexcept {
        return FindCheck(cell, "Highlight")->IsEnabled() && FindCheck(cell, "Isolate")->IsEnabled();
    };
    CHECK(enabled(first.Get()));
    details.preview.SetMinimumLod(1);
    CHECK(!enabled(first.Get()) && enabled(second.Get()) && enabled(slot.Get()));
    // 다시 지은 행도 같다.
    CHECK(!enabled(details.NameCell(0, 0).Get()));
    details.preview.SetMinimumLod(0);
    CHECK(enabled(details.NameCell(0, 0).Get()));
}

// 없어진 슬롯의 표시는 풀린다. 놓은 뒤에는 옛 체크가 아무것도 바꾸지 않는다.
TEST(MeshDetailsMarks_DropsMissing) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    details.layout->AddSlot();
    const uint32 last = details.layout->SlotCount() - 1;
    details.preview.IsolateSlot(last);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(details.layout->SlotCount() == last);
    CHECK(!details.preview.IsolatedSlot().HasValue());

    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    REQUIRE(name);
    details.layout->Release();
    Press(*FindCheck(name.Get(), "Highlight"));
    CHECK(!details.preview.HighlightedSection().HasValue());
}

} // namespace mesh_details_mark_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
