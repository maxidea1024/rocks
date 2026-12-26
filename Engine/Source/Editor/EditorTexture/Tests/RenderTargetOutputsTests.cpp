#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorFramework/Tests/ShellNotificationTestSupport.h"
#include "../../EditorFramework/Tests/ShellTestShaper.h"
#include "../Private/RenderTargetKinds.h"
#include "../Private/RenderTargetOutputs.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetKindMenuNames.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>

// render target 에셋의 문맥 메뉴와 알림의 시험이다(Docs/Design/RenderTargetTexture.ko.md
// 8.1–8.3절). 항목은 실제 종류 등록부와 메뉴 등록부로 채운다. 글자 모양은 보지 않는다.
namespace render_target_outputs_tests_file {

using namespace rocks;
using shell_notification_test::NoticeSubText;

namespace {

constexpr Vec2 OutputsUiArea{800, 600};
constexpr StringView StaticRow = "Create Static Texture";
constexpr StringView ExportRow = "Export to File...";

AssetId IdOf(uint64 value) noexcept {
    return AssetId{0x5254, value};
}

// 종류·메뉴·알림을 갖추고 장면은 그리지 않는 셸이다.
struct OutputsScene {
    OutputsScene() noexcept
        : types(allocator), module(types, allocator), extensions(allocator), menus(allocator),
          kinds(allocator, nullptr), registration(allocator), outputs(allocator), app(allocator) {
        ready = PrepareMenus() && PrepareUi();
    }

    ~OutputsScene() noexcept {
        outputs.Release();
        registration.Release();
        kinds.AttachMenus(nullptr);
        notifications.Detach();
        CHECK(module.Unregister());
        CHECK(types.Shutdown());
    }

    // 고른 형식들의 공통 종류 메뉴를 셸처럼 채운다.
    bool Fill(Span<const TypeId> selectedTypes, Span<const AssetId> selected) noexcept {
        String name(allocator);
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *anchor);
        if (!context || !kinds.MenuName(kinds.CommonKindType(selectedTypes), name)) {
            return false;
        }

        ui::MenuBuilder builder(context.Value(), anchor.Get());
        editor::AssetContextMenuContext assets;
        assets.assets = selected;
        editor::MenuFillContext fill;
        if (!fill.Add(assets) || !menus.Fill(name.View(), builder, fill)) {
            return false;
        }

        auto made = builder.MakePanel();
        if (!made) {
            return false;
        }

        panel = made.Value();
        return true;
    }

    // 채운 메뉴에서 글이 label인 줄이다(없으면 null).
    ui::MenuRow* Row(StringView label) const noexcept {
        for (usize index = 0; index < panel->ChildCount(); ++index) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(index));
            if (row != nullptr && row->LabelText() == label) {
                return row;
            }
        }

        return nullptr;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration module;
    editor::ShellExtensions extensions;
    editor::MenuRegistry menus;
    editor::AssetKindRegistry kinds;
    editor::EditorNotifications notifications;
    editor::RenderTargetKinds registration;
    editor::RenderTargetOutputs outputs;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::MenuAnchor> anchor;
    SharedPtr<ui::NotificationList> list;
    SharedPtr<ui::MenuPanel> panel;
    editor::MenuOwnerToken browser;
    bool ready = false;

private:
    bool PrepareMenus() noexcept {
        auto owner = menus.CreateOwner("Browser");
        if (!owner || !RegisterTextureTypes(module)) {
            return false;
        }

        browser = Move(owner.Value());
        kinds.AttachMenus(&menus);
        kinds.SetTypes(&types);
        return menus.RegisterMenu(browser, editor::AssetContextMenuBase) &&
               registration.Register(kinds, extensions, nullptr, {}) &&
               outputs.Register({extensions, menus, notifications}, {});
    }

    bool PrepareUi() noexcept {
        auto madeShaper = SharedPtr<editor::ShellTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto menuAnchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator, allocator);
        if (!madeShaper || !overlay || !menuAnchor) {
            return false;
        }

        shaper = madeShaper.Value();
        root = overlay.Value();
        anchor = menuAnchor.Value();
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !root->TryAddSlot(anchor, 0) || !root->TryAddSlot(made.Value(), 1)) {
            return false;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        return app.UpdatePaintCache(ui::Geometry::Root(OutputsUiArea, {}), 1).IsOk();
    }
};

} // namespace

// 정적 텍스처는 모든 render target의 메뉴에, 내보내기는 2D에만 있다. 종류를 섞어 고르면 추상
// 종류의 메뉴가 열려 정적 텍스처만 남는다. 여럿을 고르면 내보내기가 꺼진다.
TEST(RenderTargetOutputs_MenuRows) {
    OutputsScene scene;
    REQUIRE(scene.ready);
    const TypeId flat = ObjectTypeIdOf<RenderTargetTexture2D>();
    const TypeId cube = ObjectTypeIdOf<RenderTargetTextureCube>();
    const AssetId assets[] = {IdOf(1), IdOf(2)};
    const Span<const AssetId> both(assets, 2);

    const TypeId oneFlat[] = {flat};
    REQUIRE(scene.Fill(oneFlat, both.Left(1)));
    REQUIRE(scene.Row(StaticRow) != nullptr && scene.Row(ExportRow) != nullptr);
    CHECK(scene.Row(StaticRow)->IsEnabled() && scene.Row(ExportRow)->IsEnabled());

    const TypeId twoFlat[] = {flat, flat};
    REQUIRE(scene.Fill(twoFlat, both));
    REQUIRE(scene.Row(StaticRow) != nullptr && scene.Row(ExportRow) != nullptr);
    CHECK(scene.Row(StaticRow)->IsEnabled() && !scene.Row(ExportRow)->IsEnabled());

    const TypeId oneCube[] = {cube};
    REQUIRE(scene.Fill(oneCube, both.Left(1)));
    CHECK(scene.Row(StaticRow) != nullptr && scene.Row(ExportRow) == nullptr);

    const TypeId mixed[] = {flat, cube};
    CHECK(scene.kinds.CommonKindType(mixed) == ObjectTypeIdOf<RenderTargetTexture>());
    REQUIRE(scene.Fill(mixed, both));
    CHECK(scene.Row(StaticRow) != nullptr && scene.Row(ExportRow) == nullptr);

    // 놓으면 항목이 남지 않는다.
    scene.outputs.Release();
    REQUIRE(scene.Fill(oneFlat, both.Left(1)));
    CHECK(scene.Row(StaticRow) == nullptr && scene.Row(ExportRow) == nullptr);
}

// 장면을 그리지 않으면 시작하지 못한 까닭을 에셋마다 알린다. 시작하지 못한 내보내기는 다음을 막지
// 않는다.
TEST(RenderTargetOutputs_NoticesWithoutScenes) {
    constexpr StringView Reason = "The editor is not rendering the scene.";
    OutputsScene scene;
    REQUIRE(scene.ready);
    const AssetId assets[] = {IdOf(1), IdOf(2)};
    scene.outputs.CreateStaticTextures(assets);
    REQUIRE(scene.list->Count() == 2);
    CHECK(NoticeSubText(*scene.list, 0) == Reason && NoticeSubText(*scene.list, 1) == Reason);

    scene.outputs.Export(assets[0], {});
    CHECK(!scene.outputs.IsExporting());
    REQUIRE(scene.list->Count() == 3);
    CHECK(NoticeSubText(*scene.list, 2) == Reason);
}

} // namespace render_target_outputs_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
