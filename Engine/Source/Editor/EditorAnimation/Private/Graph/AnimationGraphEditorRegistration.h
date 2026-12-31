#pragma once

#include "../Preview/AnimationPreviewMenus.h"
#include "AnimationGraphEditorNodes.h"
#include "AnimationGraphSignatures.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>

namespace rocks::ui {

class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPreferences;
class AnimationGraphWindow;
class AnimationSkeletonPreferences;
class AssetBrowsingToken;
class AssetKindRegistry;
class EditorCommands;
class EditorNotifications;
class EditorViewportModuleApi;
class MenuRegistry;
class RelatedAssetHistory;
class ShellExtensions;
struct PanelSelfCheckContext;

// 애니메이션 그래프 편집기의 셸 등록이다(Docs/Design/AnimationGraph 24.2절): 에셋 종류, 새로
// 만들기, 명령 셋, 툴바, 편집기, 저장 전 hook, 프레임 확장. 노드 등록부와 열린 창의 목록을 갖는다.
// 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(), .kinds = shell->AssetKinds(),
//                                .commands = shell->Commands(), .menus = shell->Menus(),
//                                .notifications = shell->Notifications(),
//                                .preferences = preferences,
//                                .skeletons = skeletons},
//                               context.Lease());
//   registration.Release();
class AnimationGraphEditorRegistration final : public AnimationPreviewFinder {
public:
    // Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        EditorNotifications& notifications;
        // 열린 창이 나눠 쓰는 사용자 설정이다.
        AnimationGraphPreferences& preferences;
        AnimationSkeletonPreferences& skeletons;
        // 미리 보기의 조명 설정을 맡은 모듈이다. 없어도 된다.
        EditorViewportModuleApi* viewports = nullptr;
        // 연 에셋의 기록이다. 없으면 창에 관련 에셋 줄이 없다.
        RelatedAssetHistory* relatedAssets = nullptr;
    };

    explicit AnimationGraphEditorRegistration(Allocator& allocator) noexcept;
    ~AnimationGraphEditorRegistration() noexcept;

    AnimationGraphEditorRegistration(const AnimationGraphEditorRegistration&) = delete;
    AnimationGraphEditorRegistration& operator=(const AnimationGraphEditorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;

    // 열린 창의 내용과 그래프 세션을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    // 열린 창을 차례로 맞춘다. 셸 프레임마다 온다.
    void Tick() noexcept;

    // 독 영역이 docks인 살아 있는 창이다. 없으면 빈 참조다.
    SharedPtr<AnimationGraphWindow> FindWindow(const ui::Element* docks) const noexcept;

    // 살아 있는 창마다 visitor를 부른다. 그동안 창을 만들지 않는다.
    void VisitWindows(
        const Delegate<void(const SharedPtr<AnimationGraphWindow>&)>& visitor) const noexcept;

    // viewport가 이 편집기의 창의 것이면 그 미리 보기다. 아니면 빈 참조다.
    SharedPtr<AnimationPreviewControl>
    FindPreview(const ui::Element* viewport) const noexcept override;
    AnimationPreviewWindow FindPreviewWindow(const ui::Element* docks) const noexcept override;

    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 밀린 일이 있는 창이 있어 다음 프레임이 필요한지다.
    bool NeedsFrames() const noexcept;

    AnimationGraphEditorNodes& Nodes() noexcept {
        return nodes_;
    }

    AnimationGraphSignatures& Signatures() noexcept {
        return signatures_;
    }

private:
    Result<void> RegisterKind(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterCommands(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterToolBar(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<void> RegisterEditor(const Shell& shell, const ModuleLease& lease) noexcept;
    Result<void> RegisterPreSave(const ModuleLease& lease) noexcept;
    Result<void> RegisterFrame(const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    Result<void> KeepWindow(const SharedPtr<AnimationGraphWindow>& window) noexcept;
    Result<void> Save(const AssetPreSaveArgs& args) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    AssetKindRegistry* kinds_ = nullptr;
    EditorCommands* commands_ = nullptr;
    AnimationGraphPreferences* preferences_ = nullptr;
    EditorViewportModuleApi* viewports_ = nullptr;
    RelatedAssetHistory* relatedAssets_ = nullptr;
    AnimationSkeletonPreferences* skeletons_ = nullptr;
    AnimationGraphEditorNodes nodes_;
    // 열린 창이 붙잡은 그래프의 적용한 서명이다.
    AnimationGraphSignatures signatures_;
    // 첫 Register가 만들고 다시 올릴 때도 같은 것을 쓴다. 열린 창의 명령 목록이 함께 쥔다.
    SharedPtr<ui::CommandSet> commandSet_;
    // 닫힌 것은 다음 창을 만들 때 치운다.
    Array<WeakPtr<AnimationGraphWindow>> windows_;
    AssetKindToken kind_;
    AssetKindToken creation_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken editor_;
    ShellExtensionToken preSave_;
    ShellExtensionToken frame_;
    // 스켈레톤을 고르거나 이름을 짓는 중인 새 에셋이다. 만들기 재료가 약하게 가리킨다.
    SharedPtr<AssetBrowsingToken> pending_;
};

} // namespace rocks::editor
