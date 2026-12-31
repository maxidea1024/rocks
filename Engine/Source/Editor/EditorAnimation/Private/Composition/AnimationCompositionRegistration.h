#pragma once

#include "../Preview/AnimationPreviewMenus.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class ModuleLease;

} // namespace rocks

namespace rocks::ui {

class CommandSet;
class Element;
class ToolBarBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionWindow;
class AnimationSkeletonPreferences;
class AnimationTimelinePreferences;
class AssetBrowsingToken;
class AssetKindRegistry;
class EditorCommands;
class EditorNotifications;
class EditorViewportModuleApi;
class MenuFillContext;
class MenuRegistry;
class RelatedAssetHistory;
class ShellExtensions;

// 컴포지션 편집기의 셸 등록이다(Docs/Design/AnimationComposition 13.2, 13.14절): 에셋 종류, 빈
// 컴포지션을 만드는 방법, 클립의 문맥 메뉴에서 만드는 항목, 명령 셋, 툴바의 상태 아이콘과 미리
// 보기의 메시, 미리 보기 viewport의 LOD, 편집기.
// 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .commands = shell->Commands(), .menus = shell->Menus(),
//                                .notifications = shell->Notifications(),
//                                .preferences = timelinePreferences, .skeletons = skeletons,
//                                .platform = clipboard,
//                                .viewports = viewports},
//                               context.Lease());
//   registration.Release();
class AnimationCompositionRegistration final : public AnimationPreviewFinder {
public:
    // Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        // 열린 창이 나눠 쓰는 사용자 설정이다.
        AnimationTimelinePreferences& preferences;
        AnimationSkeletonPreferences& skeletons;
        ui::Platform platform{};
        // 미리 보기의 조명 설정을 맡은 모듈이다. 없으면 Preview Scene Settings 탭이 없다.
        EditorViewportModuleApi* viewports = nullptr;
        // 연 에셋의 기록이다. 없으면 창에 관련 에셋 줄이 없다.
        RelatedAssetHistory* relatedAssets = nullptr;
    };

    explicit AnimationCompositionRegistration(Allocator& allocator) noexcept;
    ~AnimationCompositionRegistration() noexcept;

    AnimationCompositionRegistration(const AnimationCompositionRegistration&) = delete;
    AnimationCompositionRegistration& operator=(const AnimationCompositionRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;
    // 편집기를 놓으면 host가 열린 창의 내용을 놓는다.
    void Release() noexcept;

    // 독 영역이 docks인 살아 있는 창이다. 없으면 null이다.
    SharedPtr<AnimationCompositionWindow> FindWindow(const ui::Element* docks) const noexcept;

    // --- AnimationPreviewFinder ---
    AnimationPreviewWindow FindPreviewWindow(const ui::Element* docks) const noexcept override;
    SharedPtr<AnimationPreviewControl>
    FindPreview(const ui::Element* viewport) const noexcept override;

private:
    Result<void> RegisterKinds(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterCommands(EditorCommands& commands, const ModuleLease& lease) noexcept;
    Result<void> RegisterMenus(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<void> KeepWindow(const SharedPtr<AnimationCompositionWindow>& window) noexcept;
    Result<void> FillToolBar(ui::ToolBarBuilder& bar, const MenuFillContext& context) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    AnimationTimelinePreferences* preferences_ = nullptr;
    ui::Platform platform_{};
    EditorViewportModuleApi* viewports_ = nullptr;
    RelatedAssetHistory* relatedAssets_ = nullptr;
    AnimationSkeletonPreferences* skeletons_ = nullptr;
    // 툴바와 self-test가 독 영역으로 찾는다.
    Array<WeakPtr<AnimationCompositionWindow>> windows_;
    AssetKindToken kind_;
    AssetKindToken creation_;
    // 등록부가 빌린다. 열린 창의 명령 목록도 읽으므로 모듈이 내려갈 때까지 산다.
    SharedPtr<ui::CommandSet> commandSet_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken editor_;
    // 스켈레톤을 고르거나 이름을 짓는 중인 새 에셋이다. 만들기 재료가 약하게 가리킨다.
    SharedPtr<AssetBrowsingToken> pending_;
};

} // namespace rocks::editor
