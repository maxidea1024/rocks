#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Overview/MaterialTextureList.h"
#include "../Private/Parameters/MaterialTableRow.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 표의 시험이다(Docs/Design/MaterialEditor 13.5절 MED75): 이름과 수의 칸, 누르기, 줄이
// 바뀌어도 남는 선택.
#if ROCKS_WITH_EDITOR_DATA

namespace material_texture_list_tests_file {

using namespace rocks;
using editor::GraphNodePlace;
using editor::MaterialTextureList;
using editor::MaterialTextureUse;

namespace {

constexpr Vec2 TextureListWindow{320, 240};
constexpr Vec2 RowPoint{20, 10};
constexpr Guid RockKey{0x544c, 1};
constexpr Guid SandKey{0x544c, 2};
constexpr Guid SnowKey{0x544c, 3};
constexpr uint32 ManyUses = 1234;

struct ListBench {
    ListBench() noexcept : app(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return;
        }

        auto made = SharedPtr<MaterialTextureList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        list = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        list->SetOnClicked(MaterialTextureList::ClickedHandler::CreateLambda(
            [this](const MaterialTextureUse& use) noexcept { clicked = use.key; }));
        ok = root->TryAddChild(list).IsOk() && Frame();
    }

    ~ListBench() {
        app.Shutdown();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(TextureListWindow, {}), 1).IsOk();
    }

    struct Line {
        Guid key;
        StringView name;
        uint32 count = 1;
    };

    bool Show(Span<const Line> lines) noexcept {
        Array<MaterialTextureUse> uses(allocator);
        for (const Line& line : lines) {
            MaterialTextureUse use(allocator);
            use.key = line.key;
            use.count = line.count;
            if (!use.name.TryAssign(line.name) || !uses.TryPushBack(Move(use))) {
                return false;
            }
        }

        list->SetUses(Move(uses));
        return Frame();
    }

    // 보이는 index번째 줄의 column 칸 글이다.
    StringView Cell(usize index, usize column) noexcept {
        const ui::ListView& rows = *list->List();
        const ui::Element* row = index < rows.RowCount() ? rows.ChildAt(index) : nullptr;
        const auto* label =
            row != nullptr ? ui::ElementCast<ui::TextLabel>(row->ChildAt(column)) : nullptr;
        CHECK(label != nullptr);
        return label != nullptr ? label->GetText() : StringView();
    }

    bool Click(usize index) noexcept {
        const Vec2 at{RowPoint.x,
                      RowPoint.y + editor::MaterialTableRowHeight * static_cast<float>(index)};
        const Vec2 point = list->List()->GetGeometry().render.Apply(at);
        ui::PointerEvent down{ui::PointerEventType::Down, point};
        ui::PointerEvent up{ui::PointerEventType::Up, point};
        down.button = input::MouseButton::Left;
        up.button = input::MouseButton::Left;
        return app.RoutePointer(down) && app.RoutePointer(up) && Frame();
    }

    SystemAllocator allocator;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<MaterialTextureList> list;
    Guid clicked{};
    bool ok = false;
};

} // namespace

// 줄마다 이름과 자릿점을 넣은 수다. 누르면 그 줄을 알린다.
TEST(MaterialTextureList_ShowsAndClicks) {
    ListBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.list->Uses().IsEmpty());
    const ListBench::Line lines[] = {{RockKey, "T_Rock"}, {SandKey, "T_Sand", ManyUses}};
    REQUIRE(bench.Show(lines));
    REQUIRE(bench.list->List()->RowCount() == 2u);
    CHECK(bench.Cell(0, 0) == StringView("T_Rock"));
    CHECK(bench.Cell(0, 1) == StringView("1"));
    CHECK(bench.Cell(1, 0) == StringView("T_Sand"));
    CHECK(bench.Cell(1, 1) == StringView("1,234"));

    REQUIRE(bench.Click(1));
    CHECK(bench.clicked == SandKey);
    REQUIRE(bench.Click(0));
    CHECK(bench.clicked == RockKey);
}

// 줄의 차례가 바뀌어도 고른 텍스처가 그대로 골라져 있고, 사라지면 선택이 없다.
TEST(MaterialTextureList_KeepsTheChosenTexture) {
    ListBench bench;
    REQUIRE(bench.ok);
    const ListBench::Line lines[] = {{RockKey, "T_Rock"}, {SandKey, "T_Sand"}};
    REQUIRE(bench.Show(lines));
    REQUIRE(bench.Click(0));
    bench.clicked = {};
    const ListBench::Line moved[] = {
        {SnowKey, "T_Snow"}, {SandKey, "T_Sand"}, {RockKey, "T_Rock", 2}};
    REQUIRE(bench.Show(moved));
    const Optional<uint64> selected = bench.list->List()->SelectedKey();
    REQUIRE(selected.HasValue());
    CHECK(*selected == 3u);
    CHECK(bench.clicked == Guid{});

    REQUIRE(bench.Show(Span<const ListBench::Line>(moved, 2)));
    CHECK(!bench.list->List()->SelectedKey().HasValue());
}

} // namespace material_texture_list_tests_file

#endif
