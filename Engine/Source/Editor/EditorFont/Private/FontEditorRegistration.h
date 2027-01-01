#pragma once

#include "EditedFontFiles.h"
#include "EditedFontSource.h"
#include "FontAssetKinds.h"
#include "FontEditorPreferences.h"

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class FontEditorWindow;
class FontFaceEditorWindow;
class MenuRegistry;
class ShellExtensions;

// 글꼴 편집기 모듈의 셸 등록이다(Docs/Design/Font 17.3절): 명령 셋 둘, 툴바와 Asset 메뉴, 글꼴 종류
// 둘, Font와 FontFace의 편집기, Font의 썸네일을 올리고 놓는다. 모든 창이 나누는 글꼴과 사용자
// 설정도 쥔다. 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .menus = shell->Menus(), .commands = shell->Commands(),
//                                .notifications = &shell->Notifications()}, context.Lease());
//   registration.Release();
class FontEditorRegistration final {
public:
    // 셸 재료다(Release까지 산다). notifications는 null일 수 있다(시험).
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        MenuRegistry& menus;
        EditorCommands& commands;
        EditorNotifications* notifications = nullptr;
    };

    explicit FontEditorRegistration(Allocator& allocator) noexcept;
    ~FontEditorRegistration() noexcept;

    FontEditorRegistration(const FontEditorRegistration&) = delete;
    FontEditorRegistration& operator=(const FontEditorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, ModuleLease lease) noexcept;
    // 편집기(host가 그 창 내용을 놓는다)·종류·메뉴·명령 셋을 놓는다. 올리지 않았으면 아무것도 하지
    // 않는다.
    void Release() noexcept;

    bool IsRegistered() const noexcept {
        return extensions_ != nullptr;
    }

    // FontFace 창과 Font 창의 명령 셋이다(첫 Register 전이면 null — 시험).
    const ui::CommandSet* CommandSet() const noexcept {
        return faceCommandSet_.Get();
    }

    const ui::CommandSet* FontCommandSet() const noexcept {
        return fontCommandSet_.Get();
    }

    // 모든 창이 나누는 글꼴 소스다(시험).
    const EditedFontSource& Source() const noexcept {
        return source_;
    }

private:
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterMenus(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditors(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterThumbnails(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> MakeFaceWindow(const AssetEditorArgs& args) noexcept;
    Result<AssetEditorContent> MakeFontWindow(const AssetEditorArgs& args) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    void ReleaseTokens() noexcept;

    Allocator& allocator_;
    // Register가 받은 셸 재료다(Release까지).
    ShellExtensions* extensions_ = nullptr;
    // 편집기 등록을 놓으면 host가 모든 창을 놓는다. 그 뒤에 부서지도록 토큰보다 먼저 선언한다.
    EditedFontSource source_;
    EditedFontFiles files_;
    FontEditorPreferences preferences_{};
    // 명령 셋 정의다(첫 Register가 만든다 — 다시 시작하면 같은 정의를 올린다).
    SharedPtr<ui::CommandSet> faceCommandSet_;
    SharedPtr<ui::CommandSet> fontCommandSet_;
    // 만든 창 내용이다(self-test가 독 영역으로 찾는다 — 놓인 창은 다음 Make가 치운다).
    Array<WeakPtr<FontFaceEditorWindow>> faceWindows_;
    Array<WeakPtr<FontEditorWindow>> fontWindows_;
    FontAssetKinds kinds_;
    ShellExtensionToken faceEditor_;
    ShellExtensionToken fontEditor_;
    ShellExtensionToken fontThumbnail_;
    MenuOwnerToken menuOwner_;
    CommandSetToken faceCommandsToken_;
    CommandSetToken fontCommandsToken_;
};

} // namespace rocks::editor
