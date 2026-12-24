#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshClothTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>

// 스킨 메시 Details의 천 시험이다(Docs/Design/MeshEditor 12.4·12.7절 MX4b): 섹션 Clothing 콤보(글·
// 항목·묶기·바꾸기·끊기·실행 취소·묶기 실패 알림·옛 메뉴·꺼짐)와 Clothing 범주(묶음·통계·다시
// 짓기).
namespace mesh_details_cloth_tests_file {

using namespace mesh_cloth_test;

namespace {

constexpr StringView ClothTitle = "Persona editor: Section cloth changed";

// Body의 LOD lod 바인딩이 expected 하나뿐이고 그 천 lodMap이 맞는지다.
bool BoundOnlyTo(Scene& scene, uint32 lod, const SkeletalMeshClothBinding& expected) noexcept {
    return scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        const Array<SkeletalMeshClothBinding>& bindings = mesh.sourceLods[lod].clothBindings;
        return bindings.Size() == 1 && bindings[0].section == expected.section &&
               bindings[0].dataIndex == expected.dataIndex &&
               bindings[0].clothLod == expected.clothLod &&
               mesh.clothing[expected.dataIndex].lodMap[lod] ==
                   static_cast<int32>(expected.clothLod);
    });
}

bool Unbound(Scene& scene, uint32 lod) noexcept {
    return scene.ReadBody([lod](const SkeletalMesh& mesh) noexcept {
        for (usize cloth = 0; cloth < mesh.clothing.Size(); ++cloth) {
            if (mesh.clothing[cloth].lodMap[lod] != ClothNoLod) {
                return false;
            }
        }

        return mesh.sourceLods[lod].clothBindings.IsEmpty();
    });
}

// "Clothing" 줄의 콤보다. 머티리얼 에셋 콤보도 "None"을 보이므로 글이 아니라 줄로 찾는다.
ui::ComboButton* FindClothCombo(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        const ui::TextLabel* label = ui::ElementCast<ui::TextLabel>(root->ChildAt(index));
        if (label != nullptr && ShowsAs(label->BoundText(), "Clothing")) {
            return FindPart<ui::ComboButton>(root,
                                             [](const ui::ComboButton&) noexcept { return true; });
        }
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::ComboButton* found = FindClothCombo(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

// 콤보가 text를 보이는지다.
bool ComboShows(ui::ComboButton& combo, StringView text) noexcept {
    return FindText(&combo, text) != nullptr;
}

// 천이 있는 Body의 Details다.
struct ClothBench {
    ClothBench() noexcept : window(scene.allocator, "") {
        ready = scene.ready && AddCloths(scene, false);
        if (ready) {
            auto made = UniquePtr<Sections>::TryMake(
                scene.allocator, scene, MeshEditorKind::Skeletal, true, true, nullptr, &window);
            ready = made.IsOk() && made.Value()->ready;
            if (ready) {
                details = Move(made.Value());
            }
        }
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    MeshDetailsLayout& Layout() noexcept {
        return *details->layout;
    }

    Scene scene;
    RecordingWindow window;
    UniquePtr<Sections> details;
    bool ready = false;
};

} // namespace

// 콤보는 Material Slot과 Recompute Tangents 사이에 있고, 항목은 "None"과 천 LOD마다 하나다. 메뉴로
// 묶으면 바인딩·lodMap을 쓰고, 다시 짓지 않고 살아 있는 콤보 글과 슬롯 콤보의 켜짐을 맞춘다.
TEST(MeshDetailsCloth_BindFromMenu) {
    ClothBench bench;
    REQUIRE(bench.ready);
    editor::TransactionHistory& history = bench.History();
    const usize before = history.UndoCount();
    const uint64 rowKey = bench.details->SectionKey(0, 1);
    SharedPtr<ui::Element> value = bench.details->Value(0, 1);
    CHECK(FindText(value.Get(), "Clothing") != nullptr);
    ui::ComboButton* slot = FindCombo(value.Get(), "[1] Green");
    ui::ComboButton* combo = FindClothCombo(value.Get());
    REQUIRE(slot != nullptr && combo != nullptr);
    CHECK(combo->IsEnabled());

    {
        MenuBench menu(bench.scene.allocator, value);
        REQUIRE(menu.Open(*combo));
        for (const StringView entry : {StringView("None"), StringView("Cloak - LOD0"),
                                       StringView("Cloak - LOD1"), StringView("Belt - LOD0")}) {
            CHECK(menu.Row(*combo, entry) != nullptr);
        }

        CHECK(menu.Row(*combo, "Belt - LOD1") == nullptr);
        ui::MenuRow* row = menu.Row(*combo, "Cloak - LOD1");
        REQUIRE(row != nullptr);
        row->Invoke();
    }

    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ClothTitle);
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 1, .dataIndex = 0, .clothLod = 1}));
    CHECK(bench.details->SectionKey(0, 1) == rowKey);
    CHECK(FindClothCombo(value.Get()) == combo && ComboShows(*combo, "Cloak - LOD1"));
    CHECK(!slot->IsEnabled());
    CHECK(!bench.Layout().CanChangeSectionSlot(0, 1));
    CHECK(bench.Layout().CanChangeSectionSlot(0, 0));

    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(Unbound(bench.scene, 0));
    CHECK(FindClothCombo(value.Get()) == combo && ComboShows(*combo, "None"));
    CHECK(slot->IsEnabled());
    REQUIRE(bench.scene.commands.Redo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 1, .dataIndex = 0, .clothLod = 1}));
    CHECK(FindClothCombo(value.Get()) == combo && ComboShows(*combo, "Cloak - LOD1"));
    CHECK(bench.window.notices == 0u);
}

// 바꾸기는 끊고 묶기 하나의 기록이고(같은 천의 다른 LOD도), 끊기는 lodMap도 지운다. 지금과 같은
// 값은 기록이 없다.
TEST(MeshDetailsCloth_RebindAndUnbind) {
    ClothBench bench;
    REQUIRE(bench.ready);
    editor::TransactionHistory& history = bench.History();
    MeshDetailsLayout& layout = bench.Layout();
    const usize before = history.UndoCount();
    layout.SetSectionCloth(0, 0, MeshDetailsLayout::NoCloth, 0);
    CHECK(history.UndoCount() == before);

    layout.SetSectionCloth(0, 0, 0, 0);
    layout.SetSectionCloth(0, 0, 0, 0);
    CHECK(history.UndoCount() == before + 1);
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 0, .dataIndex = 0, .clothLod = 0}));

    layout.SetSectionCloth(0, 0, 0, 1);
    CHECK(history.UndoCount() == before + 2);
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 0, .dataIndex = 0, .clothLod = 1}));

    layout.SetSectionCloth(0, 0, 1, 0);
    CHECK(history.UndoCount() == before + 3);
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 0, .dataIndex = 1, .clothLod = 0}));
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing[0].lodMap[0] == ClothNoLod;
    }));

    layout.SetSectionCloth(0, 0, MeshDetailsLayout::NoCloth, 0);
    CHECK(history.UndoCount() == before + 4);
    CHECK(Unbound(bench.scene, 0));
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(BoundOnlyTo(bench.scene, 0, {.section = 0, .dataIndex = 1, .clothLod = 0}));
    CHECK(bench.window.notices == 0u);
}

// 묶기 실패: 다른 섹션이나 메시 LOD가 쓰는 천 LOD는 UE 글의 알림이다. 묶여 있던 섹션은 끊긴
// 채("None") 기록이 남고, 끊을 것이 없으면 기록이 없다. 메시 LOD가 그 천의 다른 LOD를 쓰고 있으면
// 알림 없이 Warning만 남는다.
TEST(MeshDetailsCloth_BindFailures) {
    ClothBench bench;
    REQUIRE(bench.ready);
    editor::TransactionHistory& history = bench.History();
    MeshDetailsLayout& layout = bench.Layout();
    layout.SetSectionCloth(0, 0, 0, 0);
    layout.SetSectionCloth(1, 1, 1, 0);
    const usize before = history.UndoCount();
    WarningCapture warnings;

    // 끊을 것이 없는 실패다.
    layout.SetSectionCloth(1, 0, 0, 0);
    CHECK(history.UndoCount() == before);
    CHECK(warnings.Take() == 1u);
    CHECK(bench.window.notices == 1u);
    CHECK(bench.window.logLink);
    CHECK(bench.window.notice.View() ==
          "Failed to bind clothing asset Cloak LOD0 as LOD0 is already mapped to mesh LOD0.");

    // 천에 없는 LOD다.
    layout.SetSectionCloth(1, 0, 1, 7);
    CHECK(history.UndoCount() == before);
    CHECK(bench.window.notices == 2u);
    CHECK(bench.window.notice.View() ==
          "Failed to bind clothing asset Belt LOD7 as LOD7 does not exist.");

    // 메시 LOD 0은 이미 Cloak LOD 0을 쓴다.
    (void)warnings.Take();
    layout.SetSectionCloth(0, 1, 0, 1);
    CHECK(history.UndoCount() == before);
    CHECK(warnings.Take() == 1u);
    CHECK(bench.window.notices == 2u);

    // 묶여 있던 섹션은 끊긴다.
    SharedPtr<ui::Element> value = bench.details->Value(1, 1);
    ui::ComboButton* combo = FindClothCombo(value.Get());
    REQUIRE(combo != nullptr);
    layout.SetSectionCloth(1, 1, 0, 0);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ClothTitle);
    CHECK(Unbound(bench.scene, 1));
    CHECK(FindClothCombo(value.Get()) == combo && ComboShows(*combo, "None"));
    CHECK(bench.window.notices == 3u);
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(BoundOnlyTo(bench.scene, 1, {.section = 1, .dataIndex = 1, .clothLod = 0}));

    // 없는 천·섹션은 Warning뿐이다.
    (void)warnings.Take();
    layout.SetSectionCloth(0, 1, 2, 0);
    layout.SetSectionCloth(0, 5, 0, 0);
    CHECK(warnings.Take() == 2u);
    CHECK(history.UndoCount() == before);
}

// 메뉴가 열린 동안 문서가 바뀌면 고른 항목은 다른 천일 수 있다 — Warning뿐이다.
TEST(MeshDetailsCloth_StaleMenu) {
    ClothBench bench;
    REQUIRE(bench.ready);
    SharedPtr<ui::Element> value = bench.details->Value(0, 0);
    ui::ComboButton* combo = FindClothCombo(value.Get());
    REQUIRE(combo != nullptr);
    MenuBench menu(bench.scene.allocator, value);
    REQUIRE(menu.Open(*combo));
    ui::MenuRow* row = menu.Row(*combo, "Cloak - LOD0");
    REQUIRE(row != nullptr);

    bench.Layout().SetSectionFlag(0, 1, MeshDetailsLayout::SectionFlag::CastShadow, false);
    const usize before = bench.History().UndoCount();
    WarningCapture warnings;
    row->Invoke();
    CHECK(warnings.Take() == 1u);
    CHECK(bench.History().UndoCount() == before);
    CHECK(Unbound(bench.scene, 0));
}

// 꺼진 섹션이면 콤보가 꺼지고 쓰지 않는다. 정적 메시에는 줄이 없다.
TEST(MeshDetailsCloth_DisabledSection) {
    ClothBench bench;
    REQUIRE(bench.ready);
    bench.Layout().SetSectionEnabled(0, 0, false);
    SharedPtr<ui::Element> value = bench.details->Value(0, 0);
    ui::ComboButton* combo = FindClothCombo(value.Get());
    REQUIRE(combo != nullptr);
    CHECK(!combo->IsEnabled());
    CHECK(!bench.Layout().CanChangeSectionCloth(0, 0));
    CHECK(bench.Layout().CanChangeSectionCloth(0, 1));
    const usize before = bench.History().UndoCount();
    bench.Layout().SetSectionCloth(0, 0, 0, 0);
    CHECK(bench.History().UndoCount() == before);

    Sections box(bench.scene, MeshEditorKind::Static);
    REQUIRE(box.ready);
    CHECK(FindText(box.Value(0, 0).Get(), "Clothing") == nullptr);
    CHECK(!box.layout->CanChangeSectionCloth(0, 0));
    CHECK(box.CategoryOf("Clothing") == 0u);
}

// Clothing 범주: 천이 없으면 없고, 있으면 천마다 처음부터 펼친 묶음 하나에 통계 행 하나다. 이름이나
// 통계가 바뀌면 다시 짓는다.
TEST(MeshDetailsCloth_Category) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    CHECK(details.CategoryOf("Clothing") == 0u);

    REQUIRE(AddCloths(scene, false));
    ui::PropertyGridSource& source = details.Source();
    uint64 category = details.CategoryOf("Clothing");
    REQUIRE(category != 0u);
    REQUIRE(source.ChildCount(category) == 2u);

    const auto groupAt = [&](uint32 index) noexcept {
        return source.ChildKey(details.CategoryOf("Clothing"), index);
    };
    const auto whole = [&](uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!source.Describe(key, item)) {
            return SharedPtr<ui::Element>{};
        }

        auto made = source.MakeWholeRowElement(item, scene.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    };
    SharedPtr<ui::Element> header = whole(groupAt(1));
    CHECK(FindText(header.Get(), "Index [ 1 ]") != nullptr);
    CHECK(FindText(header.Get(), "Belt") != nullptr);
    ui::PropertyGridItem item;
    REQUIRE(source.Describe(groupAt(0), item));
    CHECK(source.InitialExpansion(item, false, false));
    REQUIRE(source.ChildCount(groupAt(0)) == 1u);

    // 열 다섯, LOD마다 두 줄이다. LOD 0은 고정 1·나머지 2, LOD 1은 고정 0·나머지 3이다.
    SharedPtr<ui::Element> stats = whole(source.ChildKey(groupAt(0), 0));
    REQUIRE(stats);
    const StringView cells[] = {
        "LOD 0", "Simul Verts", "2", "Fixed Verts", "1", "Sim Triangles", "1", "Bone Weights", "4",
        "LOD 1", "Simul Verts", "3", "Fixed Verts", "0", "Sim Triangles", "1", "Bone Weights", "4"};
    REQUIRE(stats->ChildCount() == sizeof(cells) / sizeof(cells[0]));
    for (usize index = 0; index < stats->ChildCount(); ++index) {
        const auto* label = ui::ElementCast<ui::TextLabel>(stats->ChildAt(index));
        CHECK(label != nullptr && ShowsAs(label->BoundText(), cells[index]));
    }

    // 넓으면 줄이지 않고, 좁으면 칸 안에서 말줄임해 옆 칸과 겹치지 않는다. 줄인 칸만 전체 글을
    // 툴팁으로 보인다.
    REQUIRE(stats->Prepass(1));
    const Vec2 natural = stats->GetDesiredSize();
    REQUIRE(stats->Arrange(ui::Geometry::Root(natural, {})));
    for (usize index = 0; index < stats->ChildCount(); ++index) {
        auto* label = ui::ElementCast<ui::TextLabel>(stats->ChildAt(index));
        REQUIRE(label != nullptr);
        CHECK(!label->IsElided() && !label->MakeToolTip());
    }

    const Vec2 narrow{natural.x * 0.5f, natural.y};
    REQUIRE(stats->Arrange(ui::Geometry::Root(narrow, {})));
    for (usize index = 0; index < stats->ChildCount(); ++index) {
        CHECK(stats->ChildAt(index)->GetGeometry().size.x <= narrow.x / 5);
    }

    auto* narrowHead = ui::ElementCast<ui::TextLabel>(stats->ChildAt(5));
    REQUIRE(narrowHead != nullptr);
    CHECK(narrowHead->IsElided() && narrowHead->MakeToolTip());

    // 통계만 바뀌어도, 이름만 바뀌어도 다시 짓는다. LOD 0의 정점 셋이 모두 고정이 된다.
    REQUIRE(scene.EditBody(ClothFields, [](SkeletalMesh& mesh) noexcept {
        mesh.clothing[0].lods[0].simMesh.fixedVertexCount = 3;
    }));
    stats = whole(source.ChildKey(groupAt(0), 0));
    REQUIRE(stats && stats->ChildCount() == sizeof(cells) / sizeof(cells[0]));
    const auto cell = [&stats](usize index) noexcept {
        return ui::ElementCast<ui::TextLabel>(stats->ChildAt(index));
    };
    CHECK(cell(2) != nullptr && ShowsAs(cell(2)->BoundText(), "0"));
    CHECK(cell(4) != nullptr && ShowsAs(cell(4)->BoundText(), "3"));

    const Name renamed = scene.Intern("Cape");
    REQUIRE(scene.EditBody(
        ClothFields, [renamed](SkeletalMesh& mesh) noexcept { mesh.clothing[0].name = renamed; }));
    header = whole(groupAt(0));
    CHECK(FindText(header.Get(), "Cape") != nullptr);
}

} // namespace mesh_details_cloth_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
