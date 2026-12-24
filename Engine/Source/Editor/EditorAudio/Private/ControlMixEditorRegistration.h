#pragma once

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class EditorControlMixes;
class MenuRegistry;
class ShellExtensions;

// 컨트롤 믹스 편집기의 셸 등록이다(Docs/Design/AudioSystem 3.60c.4절): 명령 셋, 툴바, 편집기. 창
// 내용은 공용 Details이고 툴바에 Activate Mix, Deactivate Mix, Deactivate All Mixes, Solo Mix가
// 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   ControlMixEditorRegistration editor(allocator);
//   (void)editor.Register({.extensions = extensions, .commands = commands, .menus = menus,
//                          .mixes = mixes}, lease);
//   editor.Release();
class ControlMixEditorRegistration final {
public:
    // 셸 재료다. Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorControlMixes& mixes;
    };

    explicit ControlMixEditorRegistration(Allocator& allocator) noexcept;
    ~ControlMixEditorRegistration() noexcept;

    ControlMixEditorRegistration(const ControlMixEditorRegistration&) = delete;
    ControlMixEditorRegistration& operator=(const ControlMixEditorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류. 실패하면 올린 것을 모두 놓는다.
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;

    // 열린 창의 내용을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

private:
    // 열린 창 하나다. 명령과 창 내용의 release가 함께 쥔다.
    struct Window {
        AssetId mix{};
        EditorControlMixes* mixes = nullptr;
        // 명령 목록은 셋을 참조로만 쥐므로 여기서 살려 둔다.
        SharedPtr<ui::CommandSet> set;
        WeakPtr<ui::CommandList> commands;
        AssetDetailsContent details{};
        // 내용이 놓였다. 메뉴 막대가 명령을 조금 더 들고 있으므로 모두 끈다.
        bool released = false;
    };

    Result<void> RegisterCommands(EditorCommands& commands, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<SharedPtr<ui::CommandList>> MakeCommands(const SharedPtr<Window>& window,
                                                    const ui::BindingManager& bindings) noexcept;
    static void ReleaseWindow(Window& window) noexcept;
    // 닫힌 창을 빼고 새 창을 적는다.
    Result<void> KeepWindow(const SharedPtr<Window>& window) noexcept;
    bool SelfCheck(const ui::Element& content) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorControlMixes* mixes_ = nullptr;
    // 첫 Register가 만들고 다시 올릴 때도 같은 것을 쓴다. 열린 창의 명령 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> commandSet_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken editor_;
    // 만든 창이다(self-test가 내용으로 찾는다).
    Array<WeakPtr<Window>> windows_;
};

} // namespace rocks::editor
