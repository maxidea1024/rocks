#pragma once

#include "RenderTargetCaptures.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class Element;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorNotifications;
class RenderTargetSaveDialog;

// 메뉴 묶음의 이름이다.
inline constexpr StringView RenderTargetOutputMenuSection = "RenderTargetActions";

// render target 에셋의 문맥 메뉴 두 항목이다(Docs/Design/RenderTargetTexture.ko.md 8.1–8.3절):
// 정적 텍스처로 바꾸기와 파일로 내보내기. 읽어 오는 동안 셸의 프레임을 돌리고 결과를 알림으로
// 보인다. UI 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)outputs.Register({shell->Extensions(), shell->Menus(), shell->Notifications()}, lease);
//   outputs.Release();
class RenderTargetOutputs final {
public:
    // Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        MenuRegistry& menus;
        EditorNotifications& notifications;
    };

    explicit RenderTargetOutputs(Allocator& allocator) noexcept;
    ~RenderTargetOutputs() noexcept;

    RenderTargetOutputs(const RenderTargetOutputs&) = delete;
    RenderTargetOutputs& operator=(const RenderTargetOutputs&) = delete;

    // 메뉴와 프레임 확장을 올린다. 오류: 두 번 AlreadyExists, 등록의 오류(올린 것은 모두 놓는다).
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;
    void Release() noexcept;

    // assets마다 정적 텍스처를 만들기 시작한다.
    void CreateStaticTextures(Span<const AssetId> assets) noexcept;
    // asset을 읽은 뒤 from이 붙은 창에서 저장 창을 연다. 그 사이 from이 사라졌으면 알리고 끝낸다.
    void Export(const AssetId& asset, const WeakPtr<ui::Element>& from) noexcept;

    // 문맥(AssetContextMenuContext)의 에셋으로 항목을 채운다. canExport는 파일로 내보낼 수 있는
    // 종류(2D)인가다. 오류: 문맥에 에셋이 없음 NotFound, 할당 실패.
    Result<void> FillMenu(ui::MenuBuilder& menu, const MenuFillContext& context,
                          bool canExport) noexcept;

private:
    Result<void> RegisterMenus(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    void FinishStaticTexture(const AssetId& asset, Result<RenderTargetImages>& images) noexcept;
    void FinishExport(const AssetId& asset, const WeakPtr<ui::Element>& from,
                      Result<RenderTargetImages>& images) noexcept;
    // asset의 논리 경로다. 색인에 없으면 NotFound, 세션이 없으면 NotReady다.
    Result<StringView> PathOf(const AssetId& asset) const noexcept;
    // 알림에 보일 이름이다.
    Text NameOf(const AssetId& asset) const noexcept;
    void NotifyDone(Text&& text) noexcept;
    // 까닭과 함께 알린다.
    void NotifyFailed(Text&& text, ErrorCode error) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    RenderTargetCaptures captures_;
    SharedPtr<RenderTargetSaveDialog> dialog_;
    // 마지막으로 연 메뉴의 에셋이다. 항목의 동작이 쓴다.
    Array<AssetId> menuAssets_;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken frame_;
};

} // namespace rocks::editor
