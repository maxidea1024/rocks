#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/Views/AssetBrowserCreateMenu.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Add 메뉴의 범주 내용 시험이다(Docs/Design/RocksStrata 33.12절 9): createMenu가 같은 종류는 하위
// 메뉴 하나로 모여 다른 종류 뒤에 온다. 만들 수 없는 종류와 다른 범주는 나오지 않는다.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_browser_create_menu_tests_file {

using namespace rocks;
using editor::AssetCategory;
using editor::AssetCategoryBit;
using editor::AssetKindDesc;

struct KindRow {
    uint64 type;
    TextLiteral name;
    Text menu;
    AssetCategory category;
    bool create;
};

TEST(AssetBrowser_CreateMenuGroupsKinds) {
    SystemAllocator allocator;
    editor::AssetKindRegistry kinds(allocator);
    const KindRow rows[] = {
        {1, Invariant("Bus"), Invariant("Modulation"), AssetCategory::Audio, true},
        {2, Invariant("Clip"), {}, AssetCategory::Audio, true},
        {3, Invariant("Line"), {}, AssetCategory::Audio, false},
        {4, Invariant("Mix"), Invariant("Modulation"), AssetCategory::Audio, true},
        {5, Invariant("Hidden"), Invariant("Other"), AssetCategory::Audio, false},
        {6, Invariant("Table"), Invariant("Modulation"), AssetCategory::Misc, true}};
    editor::AssetKindToken tokens[6];
    usize count = 0;
    for (const KindRow& row : rows) {
        editor::AssetCreator create;
        if (row.create) {
            create =
                editor::AssetCreator::CreateLambda([](const editor::AssetCreateArgs&) noexcept {
                    return Result<AssetId>::Failure(ErrorCode::Unsupported);
                });
        }

        auto token = kinds.Register({.type = TypeId{77, row.type},
                                     .displayName = Text(row.name),
                                     .categories = AssetCategoryBit(row.category),
                                     .create = Move(create),
                                     .createMenu = row.menu.Clone()});
        REQUIRE(token);
        tokens[count++] = Move(token.Value());
    }

    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<ui::TextShaper> labels = shaper.Value();
    ui::Application app(allocator);
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator, allocator, app,
        ui::MenuLabelFactory::CreateLambda(
            [&allocator, labels](const Text& text, const ui::FontStyle& font) noexcept {
                return ui::MakeStyledLabel(allocator, labels, text, font);
            }));
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), nullptr);
    usize direct = 0;
    usize* entries = &direct;
    REQUIRE(editor::FillCreatableKinds(
        allocator, menu, kinds, AssetCategoryBit(AssetCategory::Audio),
        [entries](ui::MenuBuilder& target, const AssetKindDesc& kind) noexcept {
            ++*entries;
            target.AddEntry(kind.displayName, {});
        }));
    CHECK(direct == 1);
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    REQUIRE(panel.Value()->ChildCount() == 2);
    const StringView expected[] = {"Clip", "Modulation"};
    for (usize at = 0; at < 2; ++at) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(at));
        REQUIRE(row != nullptr && row->ChildCount() != 0);
        CHECK(ui::StaticElementCast<ui::TextLabel>(row->ChildAt(0))->GetText() == expected[at]);
    }
}

// createSection이 같은 종류는 제목 아래에 모인다. 제목 없는 종류가 앞, 하위 메뉴가 뒤다(33.12절
// 10 — UE Texture 메뉴의 Render Target 묶음).
TEST(AssetBrowser_CreateMenuSections) {
    SystemAllocator allocator;
    editor::AssetKindRegistry kinds(allocator);
    struct SectionRow {
        TextLiteral name;
        Text menu;
        Text section;
    };
    const SectionRow rows[] = {{Invariant("Array"), {}, Invariant("Target")},
                               {Invariant("Plain"), {}, {}},
                               {Invariant("Deep"), Invariant("More"), {}},
                               {Invariant("Cube"), {}, Invariant("Target")}};
    editor::AssetKindToken tokens[4];
    usize count = 0;
    for (const SectionRow& row : rows) {
        auto token =
            kinds.Register({.type = TypeId{78, count + 1},
                            .displayName = Text(row.name),
                            .categories = AssetCategoryBit(AssetCategory::Texture),
                            .create = editor::AssetCreator::CreateLambda(
                                [](const editor::AssetCreateArgs&) noexcept {
                                    return Result<AssetId>::Failure(ErrorCode::Unsupported);
                                }),
                            .createMenu = row.menu.Clone(),
                            .createSection = row.section.Clone()});
        REQUIRE(token);
        tokens[count++] = Move(token.Value());
    }

    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    const SharedPtr<ui::TextShaper> labels = shaper.Value();
    ui::Application app(allocator);
    auto context = SharedPtr<ui::MenuContext>::TryMake(
        allocator, allocator, app,
        ui::MenuLabelFactory::CreateLambda(
            [&allocator, labels](const Text& text, const ui::FontStyle& font) noexcept {
                return ui::MakeStyledLabel(allocator, labels, text, font);
            }));
    REQUIRE(context);
    ui::MenuBuilder menu(context.Value(), nullptr);
    REQUIRE(
        editor::FillCreatableKinds(allocator, menu, kinds, AssetCategoryBit(AssetCategory::Texture),
                                   [](ui::MenuBuilder& target, const AssetKindDesc& kind) noexcept {
                                       target.AddEntry(kind.displayName, {});
                                   }));
    auto panel = menu.MakePanel();
    REQUIRE(panel);
    // 행이 아닌 것은 구분선과 제목이다: Plain, 구분선, 제목, Array, Cube, 구분선, More.
    const StringView expected[] = {"Plain", "", "", "Array", "Cube", "", "More"};
    REQUIRE(panel.Value()->ChildCount() == 7);
    for (usize at = 0; at < 7; ++at) {
        auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(at));
        CHECK((row == nullptr) == expected[at].IsEmpty());
        if (row != nullptr) {
            REQUIRE(row->ChildCount() != 0);
            CHECK(ui::StaticElementCast<ui::TextLabel>(row->ChildAt(0))->GetText() == expected[at]);
        }
    }
}

} // namespace asset_browser_create_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
