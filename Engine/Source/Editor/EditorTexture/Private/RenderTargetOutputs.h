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

namespace rocks {

struct AssetIndexEntry;

} // namespace rocks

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
    // 한 번에 하나다. 앞의 것이 끝나지 않았으면(IsExporting) Busy를 알린다.
    void Export(const AssetId& asset, const WeakPtr<ui::Element>& from) noexcept;

    // 읽는 중이거나 저장 창이 끝나지 않았는지다.
    bool IsExporting() const noexcept;

    // 문맥(AssetContextMenuContext)의 에셋으로 항목을 채운다. 앞의 것은 모든 render target의,
    // 뒤의 것은 2D의 메뉴다. 오류: 문맥에 에셋이 없음 NotFound, 할당 실패.
    Result<void> FillStaticEntry(ui::MenuBuilder& menu, const MenuFillContext& context) noexcept;
    Result<void> FillExportEntry(ui::MenuBuilder& menu, const MenuFillContext& context) noexcept;

private:
    Result<void> RegisterMenus(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    void FinishStaticTexture(const AssetId& asset, Result<RenderTargetImages>& images) noexcept;
    void FinishExport(const AssetId& asset, const WeakPtr<ui::Element>& from,
                      Result<RenderTargetImages>& images) noexcept;
    // 셸이 장면 그리기를 뗀다. 남은 요청을 버린다.
    void Stop() noexcept;
    // asset의 색인 항목이다. 없으면 NotFound, 세션이 없으면 NotReady다.
    Result<const AssetIndexEntry*> EntryOf(const AssetId& asset) const noexcept;
    // asset의 폴더에 에셋을 만들 수 없는지다(엔진 콘텐츠).
    bool IsReadOnly(const AssetId& asset) const noexcept;
    // 알림에 보일 이름이다.
    Text NameOf(const AssetId& asset) const noexcept;
    void NotifyDone(Text&& text) noexcept;
    // 까닭과 함께 알린다. reason이 비었으면 오류의 이름이 까닭이다.
    void NotifyFailed(Text&& text, ErrorCode error, Text&& reason = {}) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    RenderTargetCaptures captures_;
    SharedPtr<RenderTargetSaveDialog> dialog_;
    // 마지막으로 연 메뉴의 에셋이다. 항목의 동작이 쓴다.
    Array<AssetId> menuAssets_;
    // 내보낼 것을 읽는 중이다.
    bool isReadingExport_ = false;
    MenuOwnerToken menuOwner_;
    ShellExtensionToken frame_;
};

} // namespace rocks::editor
