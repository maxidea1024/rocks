#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/UiFramework/Tests/BasicsBench.h"
#include "../Private/MaterialEditorRegistration.h"
#include "MaterialInstanceAssetBench.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 에셋 메뉴 Create Material Instance의 이름 짓기 시험이다(Docs/Design/MaterialEditor 15.5절 15,
// Docs/Design/RocksStrata 33.12절 10).
namespace material_instance_naming_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace material_instance_asset_test;

namespace {

constexpr StringView MaterialMenu = "AssetBrowser.AssetContextMenu.Material";
constexpr StringView CreateRow = "Create Material Instance";

// 이름 짓기를 받아 두는 에셋 브라우저다.
class NamingBrowser final : public AssetBrowsingProvider {
public:
    explicit NamingBrowser(Allocator& allocator) noexcept : name(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ShowAssets(Span<const AssetId>) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ImportInto(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginCreate(AssetInlineCreateArgs&& args) noexcept override {
        if (create.IsBound()) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        create = Move(args.create);
        return name.TryAssign(args.name);
    }

    String name;
    AssetCreator create;
};

struct NamingScene {
    NamingScene() noexcept
        : extensions(ui.allocator), kinds(ui.allocator, nullptr), commands(ui.allocator),
          menus(ui.allocator), browsing(ui.allocator), browser(ui.allocator),
          registration(ui.allocator) {
        auto menuAnchor = SharedPtr<ui::MenuAnchor>::TryMake(ui.allocator, ui.allocator);
        auto made = menus.CreateOwner("MaterialNamingTest");
        ui.shaper = ui::MakeShaper(ui.allocator);
        if (!assets.ok || !menuAnchor || !made || !ui.shaper || !ui.Make(menuAnchor.Value())) {
            return;
        }

        anchor = menuAnchor.Value();
        owner = Move(made.Value());
        extensions.AttachAssetSession(&assets.Session());
        ready = menus.RegisterMenu(owner, MaterialMenu) &&
                browsing.AddProvider(browser, nullptr, StringView()) && Register();
    }

    ~NamingScene() noexcept {
        registration.Release();
        browsing.RemoveProvider(browser);
        extensions.AttachAssetSession(nullptr);
    }

    bool Register() noexcept {
        return registration
            .Register(
                {.extensions = extensions, .kinds = kinds, .commands = commands, .menus = menus},
                {})
            .IsOk();
    }

    // rock의 메뉴에서 만들기를 누른다.
    bool PressCreate() noexcept {
        auto context = ui::MenuContext::ForElement(ui.allocator, *ui.host, ui.shaper, *anchor);
        if (!context) {
            return false;
        }

        const AssetId parents[] = {assets.rock};
        AssetContextMenuContext selected{.assets = parents, .browsing = &browsing};
        MenuFillContext fill;
        ui::MenuBuilder menu(context.Value(), anchor.Get());
        if (!fill.Add(selected) || !menus.Fill(MaterialMenu, menu, fill)) {
            return false;
        }

        auto panel = menu.MakePanel();
        if (!panel) {
            return false;
        }

        for (usize index = 0; index < panel.Value()->ChildCount(); ++index) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel.Value()->ChildAt(index));
            if (row != nullptr && row->LabelText() == CreateRow) {
                row->Invoke();
                return true;
            }
        }

        return false;
    }

    Result<AssetId> Name(StringView path) noexcept {
        const AssetCreator create = Move(browser.create);
        return create.Execute({.path = path, .type = ObjectTypeIdOf<MaterialInstance>()});
    }

    InstanceAssetBench assets;
    ui::BasicsBench ui;
    SharedPtr<ui::MenuAnchor> anchor;
    ShellExtensions extensions;
    AssetKindRegistry kinds;
    EditorCommands commands;
    MenuRegistry menus;
    MenuOwnerToken owner;
    ShellAssetBrowsing browsing;
    NamingBrowser browser;
    MaterialEditorRegistration registration;
    bool ready = false;
};

} // namespace

// 지은 이름으로 고른 머티리얼의 인스턴스를 만든다. 짓는 중에 또 눌러도 앞의 것은 그대로다.
TEST(MaterialInstance_CreateMenuNamesTheInstance) {
    NamingScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.PressCreate() && scene.browser.create.IsBound());
    CHECK(!scene.browser.name.View().IsEmpty());
    REQUIRE(scene.PressCreate());
    const auto made = scene.Name(RockInstancePath);
    REQUIRE(made);
    CHECK(scene.assets.HasType(RockInstancePath, ObjectTypeIdOf<MaterialInstance>()));
    CHECK(scene.assets.ParentOf(made.Value()) == scene.assets.rock);
}

// 이름을 짓는 사이에 등록을 놓으면 그 뒤에 지은 이름으로 아무것도 만들지 않는다.
TEST(MaterialInstance_ReleaseEndsTheNaming) {
    NamingScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.PressCreate() && scene.browser.create.IsBound());
    scene.registration.Release();
    CHECK(scene.Name(RockInstancePath).Error() == ErrorCode::Cancelled);
    CHECK(!scene.assets.HasType(RockInstancePath, ObjectTypeIdOf<MaterialInstance>()));

    // 다시 올리면 다시 만든다.
    REQUIRE(scene.Register() && scene.PressCreate() && scene.browser.create.IsBound());
    CHECK(scene.Name(RockInstancePath));
}

} // namespace material_instance_naming_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
