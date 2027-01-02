#pragma once

#include "TextureEditorPreferences.h"
#include "TextureEditorWindow.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

class AssetKindRegistry;
class MenuFillContext;
class MenuRegistry;
class ShellExtensions;

// 텍스처 종류의 수다(Texture2D·Texture2DArray·VolumeTexture·TextureCube·TextureCubeArray).
inline constexpr usize TextureEditorKindCount = 5;

// 텍스처 편집기 모듈의 셸 등록이다(Docs/Design/TextureEditor.ko.md 7.3절): 명령 셋
// Strata.TextureEditor, 툴바 묶음, 텍스처 종류 다섯(셸 테이블에서 옮겨 온 표시
// 이름·아이콘·색·분류), 그 다섯을 여는 텍스처 편집기 하나를 올리고 놓는다. 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .menus = shell->Menus(), .commands = shell->Commands()},
//                               context.Lease());
//   registration.Release();
class TextureEditorRegistration final {
public:
    // 셸 재료다(Release까지 산다).
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        MenuRegistry& menus;
        EditorCommands& commands;
        // 설정 화면을 연다(없어도 된다 — 시험).
        const TextureSettingsOpener* openSettings = nullptr;
    };

    explicit TextureEditorRegistration(Allocator& allocator) noexcept;
    ~TextureEditorRegistration() noexcept;

    TextureEditorRegistration(const TextureEditorRegistration&) = delete;
    TextureEditorRegistration& operator=(const TextureEditorRegistration&) = delete;

    // 명령 셋 → 툴바 → 종류 다섯 → 편집기 → 썸네일을 올린다. 오류: 두 번 AlreadyExists, 각 등록의
    // 오류(올린 것은 모두 놓는다 — 셸 테이블에 텍스처 줄이 남아 있으면 AlreadyExists).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;
    // 썸네일·편집기(host가 그 창 내용을 놓는다)·종류·툴바·명령 셋을 놓고 설정 문맥을 뗀다. 올리지
    // 않았으면 아무것도 하지 않는다.
    void Release() noexcept;

    bool IsRegistered() const noexcept {
        return extensions_ != nullptr;
    }

    // 명령 셋이다(첫 Register 전이면 null — 시험).
    const ui::CommandSet* CommandSet() const noexcept {
        return commandSet_.Get();
    }

private:
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterKind(const Shell& shell, usize index, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterThumbnail(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<void> FillToolBar(ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // 살아 있는 창 가운데 독 영역이 docks인 것이다(없으면 null).
    SharedPtr<TextureEditorWindow> FindWindow(const ui::Element* docks) const noexcept;
    void ReleaseTokens() noexcept;

    Allocator& allocator_;
    // Register가 받은 셸 재료다(Release까지).
    ShellExtensions* extensions_ = nullptr;
    const TextureSettingsOpener* openSettings_ = nullptr;
    // 모든 창이 나누는 설정이다(첫 창이 설정 문맥을 붙인다).
    TextureEditorPreferences preferences_{};
    // 명령 셋 정의다(첫 Register가 만든다 — 다시 시작하면 같은 정의를 올린다).
    SharedPtr<ui::CommandSet> commandSet_;
    // 만든 창 내용이다(툴바·self-test가 독 영역으로 찾는다 — 놓인 창은 다음 Make가 치운다).
    Array<WeakPtr<TextureEditorWindow>> windows_;
    AssetKindToken kinds_[TextureEditorKindCount];
    ShellExtensionToken editor_;
    ShellExtensionToken thumbnail_;
    MenuOwnerToken menuOwner_;
    CommandSetToken commandsToken_;
};

} // namespace rocks::editor
