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

// 메뉴를 만드는 재료다.
struct MenuFixture {
    explicit MenuFixture(Allocator& memory) noexcept : allocator(memory), app(memory) {
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        REQUIRE(shaper);
        const SharedPtr<ui::TextShaper> labels = shaper.Value();
        Allocator* source = &allocator;
        auto made = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, app,
            ui::MenuLabelFactory::CreateLambda(
                [source, labels](const Text& text, const ui::FontStyle& font) noexcept {
                    return ui::MakeStyledLabel(*source, labels, text, font);
                }));
        REQUIRE(made);
        context = made.Value();
    }

    Allocator& allocator;
    ui::Application app;
    SharedPtr<ui::MenuContext> context;
};

editor::AssetCreator MakeCreator() noexcept {
    return editor::AssetCreator::CreateLambda([](const editor::AssetCreateArgs&) noexcept {
        return Result<AssetId>::Failure(ErrorCode::Unsupported);
    });
}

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
            create = MakeCreator();
        }

        auto token = kinds.Register({.type = TypeId{77, row.type},
                                     .displayName = Text(row.name),
                                     .categories = AssetCategoryBit(row.category),
                                     .create = Move(create),
                                     .createMenu = row.menu.Clone()});
        REQUIRE(token);
        tokens[count++] = Move(token.Value());
    }

    MenuFixture fixture(allocator);
    REQUIRE(fixture.context);
    ui::MenuBuilder menu(fixture.context, nullptr);
    usize direct = 0;
    usize* entries = &direct;
    REQUIRE(editor::FillCreatableKinds(
        allocator, menu, kinds, AssetCategoryBit(AssetCategory::Audio),
        [entries](ui::MenuBuilder& target, const editor::AssetBrowserCreateItem& item) noexcept {
            ++*entries;
            target.AddEntry(*item.name, {});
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

// 따로 등록한 만드는 방법과 머리글 묶음이다(33.12절 11).
TEST(AssetBrowser_CreateMenuShowsSectionsAndCreations) {
    SystemAllocator allocator;
    editor::AssetKindRegistry kinds(allocator);
    constexpr uint32 Material = AssetCategoryBit(AssetCategory::Material);
    constexpr TypeId Function{77, 1};
    auto function = kinds.Register({.type = Function,
                                    .displayName = Text(Invariant("Function")),
                                    .categories = Material,
                                    .create = MakeCreator(),
                                    .createSection = Text(Invariant("Advanced"))});
    auto plain = kinds.Register({.type = TypeId{77, 2},
                                 .displayName = Text(Invariant("Material")),
                                 .categories = Material,
                                 .create = MakeCreator()});
    auto layer = kinds.RegisterCreation({.type = Function,
                                         .displayName = Text(Invariant("Layer")),
                                         .defaultName = "NewLayer",
                                         .categories = Material,
                                         .create = MakeCreator(),
                                         .createSection = Text(Invariant("Layers"))});
    auto blend = kinds.RegisterCreation({.type = Function,
                                         .displayName = Text(Invariant("Blend")),
                                         .defaultName = "NewBlend",
                                         .categories = Material,
                                         .create = MakeCreator(),
                                         .createSection = Text(Invariant("Layers"))});
    REQUIRE(function && plain && layer && blend);
    CHECK(editor::HasCreatableKinds(kinds, Material));
    CHECK(!editor::HasCreatableKinds(kinds, AssetCategoryBit(AssetCategory::Audio)));

    MenuFixture fixture(allocator);
    REQUIRE(fixture.context);
    ui::MenuBuilder menu(fixture.context, nullptr);
    struct Seen {
        String names;
        uint64 creations[4] = {};
        usize count = 0;
    } seen{.names = String(allocator)};
    Seen* log = &seen;
    REQUIRE(editor::FillCreatableKinds(
        allocator, menu, kinds, Material,
        [log](ui::MenuBuilder& target, const editor::AssetBrowserCreateItem& item) noexcept {
            REQUIRE(log->count < 4);
            REQUIRE(log->names.TryAppend(item.name->SourcePattern()));
            REQUIRE(log->names.TryAppend(";"));
            log->creations[log->count++] = item.creation;
            target.AddEntry(*item.name, {});
        }));
    // 머리글 없는 것이 먼저고, 묶음은 머리글 차례, 그 안은 이름 차례다.
    CHECK(seen.names.View() == "Material;Function;Blend;Layer;");
    CHECK(seen.creations[0] == 0 && seen.creations[1] == 0);
    CHECK(seen.creations[2] == kinds.Creations()[1].id);
    CHECK(seen.creations[3] == kinds.Creations()[0].id);
}

} // namespace asset_browser_create_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
