#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/MaterialPalette.h"

#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphCommentAction.h>
#include <GraphView/GraphPalette.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/TreeView.h>

// Palette 탭 내용의 시험이다(Docs/Design/MaterialEditor 9.2절 MEN2·MEN3): 분류 콤보마다 보이는
// 항목, 묶음을 따로 바꾸기, 좁은 폭의 배치.
namespace material_palette_tests_file {

using namespace rocks;
using editor::GraphPalette;
using editor::MaterialPalette;
using editor::MaterialPaletteCategory;
using editor::test::GraphViewTestShaper;
using nodegraph::GraphActionEntry;

namespace {

constexpr Vec2 MaterialPaletteViewport{260, 400};

GraphActionEntry PaletteItem(StringView name, StringView category) noexcept {
    GraphActionEntry entry;
    entry.displayName = name;
    entry.category = category;
    return entry;
}

struct MaterialPaletteBench {
    MaterialPaletteBench() noexcept : app(allocator) {
        ok = Setup();
    }

    bool Setup() noexcept {
        auto shaper = SharedPtr<GraphViewTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return false;
        }

        auto made = SharedPtr<MaterialPalette>::TryMake(allocator, allocator,
                                                        SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || made.Value()->SetExpressions({}).Error() != ErrorCode::NotReady ||
            !made.Value()->Initialize() || !overlay.Value()->TryAddChild(made.Value())) {
            return false;
        }

        palette = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        const GraphActionEntry expressions[] = {PaletteItem("Multiply", "Math"),
                                                PaletteItem("Add", "Math"),
                                                editor::MakeCommentAction(false)};
        const GraphActionEntry functions[] = {PaletteItem("Soft Blend", "Blends"),
                                              PaletteItem("Overlay", "Math")};
        return palette->SetExpressions(expressions) && palette->SetFunctions(functions) && Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(
            app.UpdatePaintCache(ui::Geometry::Root(MaterialPaletteViewport, {}), 1));
    }

    bool Lists(StringView name) const noexcept {
        const GraphPalette& actions = *palette->Actions();
        for (usize index = 0; index < actions.EntryCount(); ++index) {
            if (actions.EntryAt(index).displayName == name) {
                return true;
            }
        }

        return false;
    }

    SystemAllocator allocator;
    SharedPtr<MaterialPalette> palette;
    SharedPtr<ui::Overlay> root;
    ui::Application app;
    bool ok = false;
};

} // namespace

TEST(MaterialPalette_CategoriesChooseEntries) {
    MaterialPaletteBench bench;
    REQUIRE(bench.ok);
    MaterialPalette& palette = *bench.palette;
    CHECK(palette.Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(palette.Category() == MaterialPaletteCategory::All);
    CHECK(palette.Actions()->EntryCount() == 5);
    CHECK(bench.Lists("Multiply") && bench.Lists("Soft Blend") && bench.Lists("New Comment"));

    // UE처럼 주석은 식 묶음에 든다.
    REQUIRE(palette.SetCategory(MaterialPaletteCategory::Expressions));
    CHECK(palette.CategoryCombo()->SelectedText() == "Expressions");
    CHECK(palette.Actions()->EntryCount() == 3);
    CHECK(!bench.Lists("Soft Blend") && bench.Lists("New Comment"));

    REQUIRE(palette.SetCategory(MaterialPaletteCategory::Functions));
    CHECK(palette.Actions()->EntryCount() == 2);
    CHECK(!bench.Lists("Multiply") && bench.Lists("Overlay") && !bench.Lists("New Comment"));

    // 고른 분류가 함수 목록이 바뀌어도 남는다.
    const GraphActionEntry changed[] = {PaletteItem("Hard Blend", "Blends")};
    REQUIRE(palette.SetFunctions(changed));
    CHECK(palette.Category() == MaterialPaletteCategory::Functions);
    CHECK(palette.Actions()->EntryCount() == 1 && bench.Lists("Hard Blend"));
    REQUIRE(palette.SetCategory(MaterialPaletteCategory::All));
    CHECK(palette.Actions()->EntryCount() == 4);
}

TEST(MaterialPalette_FillsTheTab) {
    MaterialPaletteBench bench;
    REQUIRE(bench.ok);
    const ui::Element& tree = *bench.palette->Actions()->Tree();
    const ui::Element& combo = *bench.palette->CategoryCombo();
    const auto treeBounds = tree.GetGeometry().WindowBounds();
    const auto comboBounds = combo.GetGeometry().WindowBounds();
    REQUIRE(treeBounds && comboBounds);
    // 콤보는 글 오른쪽의 남은 폭을 채우고, 트리는 그 아래를 탭 끝까지 채운다.
    CHECK(comboBounds.Value().min.x > 0 && comboBounds.Value().max.x < MaterialPaletteViewport.x);
    CHECK(comboBounds.Value().max.y < treeBounds.Value().min.y);
    CHECK(treeBounds.Value().max.x <= MaterialPaletteViewport.x);
    CHECK(treeBounds.Value().max.y <= MaterialPaletteViewport.y);
    CHECK(treeBounds.Value().max.y > MaterialPaletteViewport.y - 10);
}

} // namespace material_palette_tests_file
