#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/AssetPreview.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::ui {

class Element;
class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class HapticPreview;
class InputContextLayout;
class MenuFillContext;
class MenuRegistry;
class ShellAssetBrowsing;
class ShellExtensions;
struct PanelSelfCheckContext;

// 창 등록 이름이다(배치 파일 이름에 쓰인다 — 바꾸지 않는다).
inline constexpr StringView InputActionEditorName = "InputActionEditor";
inline constexpr StringView InputContextEditorName = "InputContextEditor";
inline constexpr StringView HapticEffectEditorName = "HapticEffectEditor";

// 입력 액션·입력 컨텍스트·진동 효과의 종류, 만들기, 편집기 창, 액션 메뉴의 "Create an Input
// Context"를 셸에 올린다(Docs/Design/InputActions 9.2·9.3절 — UE InputEditorModule). 창 내용은
// 공용 Details이고, 입력 컨텍스트는 매핑 배치(InputContextLayout)를 건다. 소유 스레드 전용이다.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)registration.Register({.extensions = shell->Extensions(),
//                                .kinds = shell->AssetKinds(),
//                                .menus = shell->Menus(),
//                                .notifications = shell->Notifications()},
//                               context.Lease());
//   registration.Release();
class InputEditorRegistration final {
public:
    // 셸 재료다. Release까지 산다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        MenuRegistry& menus;
        EditorNotifications& notifications;
    };

    // 종류 수다. 진동 감쇠는 자기 창이 없다.
    static constexpr usize KindCount = 4;

    explicit InputEditorRegistration(Allocator& allocator) noexcept;
    ~InputEditorRegistration() noexcept;

    InputEditorRegistration(const InputEditorRegistration&) = delete;
    InputEditorRegistration& operator=(const InputEditorRegistration&) = delete;

    // 오류: 두 번 AlreadyExists, 각 등록의 오류. 실패하면 올린 것을 모두 놓는다.
    Result<void> Register(const Shell& shell, const ModuleLease& lease) noexcept;

    // 열린 창의 내용을 닫고 모두 놓는다. 올리지 않았으면 할 일이 없다.
    void Release() noexcept;

    bool IsRegistered() const noexcept {
        return extensions_ != nullptr;
    }

    // actions의 컨텍스트를 만든다(메뉴 항목이 부른다). browsing이 있으면 브라우저에서 이름을 짓게
    // 하고, 없으면 제안한 이름으로 바로 만든다. 실패는 셸 알림과 로그로 알린다.
    void CreateContextFrom(Span<const AssetId> actions, ShellAssetBrowsing* browsing) noexcept;

private:
    struct WindowContent;

    Result<void> RegisterAll(const Shell& shell, const ModuleLease& lease) noexcept;
    // 진동 미리 재생과, 그것을 나아가게 하고 Tryout 동안 막는 셸 확장이다.
    Result<void> RegisterPreview(const Shell& shell, const ModuleLease& lease) noexcept;
    AssetPreview MakePreview() noexcept;
    Result<void> RegisterMenu(MenuRegistry& menus, const ModuleLease& lease) noexcept;
    Result<AssetEditorContent> Make(TypeId type, const AssetEditorArgs& args) noexcept;
    // content가 이 등록이 만든 열린 창이면 그 창을 본다(InputWindowCheck).
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // 입력 컨텍스트 창의 매핑 배치다.
    Result<SharedPtr<InputContextLayout>> MakeContextLayout(const AssetEditorArgs& args) noexcept;
    // 매핑 편집이 알릴 글을 셸 알림으로 띄운다.
    void NotifyMapping(const Text& text) noexcept;
    Result<void> FillActionMenu(ui::MenuBuilder& menu, const MenuFillContext& context) noexcept;
    // 기본값인 새 에셋이다.
    Result<AssetId> CreateDefault(const AssetCreateArgs& args) noexcept;
    Result<AssetId> CreateContext(StringView path, Span<const AssetId> actions) noexcept;
    // 만든 결과를 돌려준다. 실패면 알린다.
    Result<AssetId> Finish(StringView path, const Result<AssetId>& made,
                           const AssetOperationReport& report) noexcept;
    void NotifyCreateFailed(StringView path, ErrorCode error) noexcept;

    Allocator& allocator_;
    ShellExtensions* extensions_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    ShellExtensionToken editors_[KindCount];
    // 열린 창이다. 닫힌 것은 다음 창을 만들 때 뺀다.
    Array<WeakPtr<WindowContent>> windows_;
    AssetKindToken kinds_[KindCount];
    MenuOwnerToken menuOwner_;
    SharedPtr<HapticPreview> preview_;
    ShellExtensionToken frame_;
    ShellExtensionToken tryout_;
    // 이름을 짓는 중인 새 입력 컨텍스트다. 만드는 함수가 이 등록을 부른다.
    AssetBrowsingToken naming_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
