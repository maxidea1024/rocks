#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendWindow;
class AssetKindRegistry;
class EditorNotifications;
class MenuFillContext;
class MenuRegistry;
class ShellExtensions;

// 블렌드 편집기의 셸 등록이다(Docs/Design/AnimationBlend 10.2절): 에셋 종류, 만드는 방법 둘(축
// 하나와 둘), 툴바의 상태 아이콘, 편집기. 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .menus = shell->Menus(),
//                                .notifications = shell->Notifications(), .platform = clipboard},
//                               context.Lease());
//   registration.Release();
class AnimationBlendRegistration final {
public:
    // Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        ui::Platform platform{};
    };

    explicit AnimationBlendRegistration(Allocator& allocator) noexcept;
    ~AnimationBlendRegistration() noexcept;

    AnimationBlendRegistration(const AnimationBlendRegistration&) = delete;
    AnimationBlendRegistration& operator=(const AnimationBlendRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;
    // 편집기를 놓으면 host가 열린 창의 내용을 놓는다.
    void Release() noexcept;

    // 독 영역이 docks인 살아 있는 창이다. 없으면 null이다.
    SharedPtr<AnimationBlendWindow> FindWindow(const ui::Element* docks) const noexcept;

private:
    Result<void> RegisterKinds(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<void> KeepWindow(const SharedPtr<AnimationBlendWindow>& window) noexcept;
    Result<void> FillToolBar(ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    ui::Platform platform_{};
    // 툴바와 self-test가 독 영역으로 찾는다.
    Array<WeakPtr<AnimationBlendWindow>> windows_;
    AssetKindToken kind_;
    AssetKindToken oneAxis_;
    AssetKindToken twoAxes_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken editor_;
};

} // namespace rocks::editor
