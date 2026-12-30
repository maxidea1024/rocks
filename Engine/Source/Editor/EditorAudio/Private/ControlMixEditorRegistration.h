#pragma once

#include "ControlMixProfileEditing.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class SpinBox;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

class EditorControlMixes;
class EditorNotifications;
class MenuRegistry;
class ShellExtensions;

// 컨트롤 믹스 편집기의 셸 등록이다(Docs/Design/AudioSystem 3.60c.4절): 명령 셋, 툴바, 편집기. 창
// 내용은 프로필 번호 칸과 공용 Details다. 툴바에 Activate Mix, Deactivate Mix, Deactivate All
// Mixes, Solo Mix, Save to Profile, Load from Profile이 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   ControlMixEditorRegistration editor(allocator);
//   (void)editor.Register({.extensions = extensions, .commands = commands, .menus = menus,
//                          .notifications = notifications, .mixes = mixes}, lease);
//   editor.Release();
class ControlMixEditorRegistration final {
public:
    // 셸 재료다. Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorNotifications& notifications;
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
        // 놓이기 전까지 쓴다.
        ControlMixEditorRegistration* owner = nullptr;
        EditorControlMixes* mixes = nullptr;
        ControlMixEditTarget target{};
        // Save to Profile과 Load from Profile이 쓰는 번호다. 창마다 따로고 저장하지 않는다(UE
        // ProfileIndex — Transient).
        uint32 profile = 0;
        // 명령 목록은 셋을 참조로만 쥐므로 여기서 살려 둔다.
        SharedPtr<ui::CommandSet> set;
        WeakPtr<ui::CommandList> commands;
        AssetDetailsContent details{};
        // 창 내용이다(self-test가 가리킨다).
        const ui::Element* content = nullptr;
        // 내용이 놓였다. 메뉴 막대가 명령을 조금 더 들고 있으므로 모두 끈다.
        bool released = false;
    };

    Result<void> RegisterCommands(EditorCommands& commands, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<SharedPtr<ui::CommandList>> MakeCommands(const SharedPtr<Window>& window,
                                                    const ui::BindingManager& bindings) noexcept;
    // 프로필 번호 칸이 있는 줄이다.
    Result<SharedPtr<ui::StackPanel>>
    MakeProfileRow(const SharedPtr<Window>& window,
                   const SharedPtr<ui::TextShaper>& shaper) noexcept;
    Result<SharedPtr<ui::SpinBox>> MakeProfileBox(const SharedPtr<Window>& window,
                                                  const SharedPtr<ui::TextShaper>& shaper) noexcept;
    void SaveProfile(const Window& window) noexcept;
    void LoadProfile(const Window& window) noexcept;
    // title은 {Name}과 {Index}를 쓴다. detail은 비어도 된다.
    void NotifyProfile(const Window& window, TextLiteral title, Text&& detail,
                       bool succeeded) noexcept;
    static void ReleaseWindow(Window& window) noexcept;
    // 닫힌 창을 빼고 새 창을 적는다.
    Result<void> KeepWindow(const SharedPtr<Window>& window) noexcept;
    bool SelfCheck(const ui::Element& content) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorControlMixes* mixes_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    // 첫 Register가 만들고 다시 올릴 때도 같은 것을 쓴다. 열린 창의 명령 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> commandSet_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken editor_;
    // 만든 창이다(self-test가 내용으로 찾는다).
    Array<WeakPtr<Window>> windows_;
};

} // namespace rocks::editor
