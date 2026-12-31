#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Preview/MaterialSettingsOpener.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetBrowsingToken.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetKindToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Commands.h>

namespace rocks {

class MaterialCookCatalog;
class NamePool;

} // namespace rocks

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorNotifications;
class EditorPreviewViewport;
class EditorViewportModuleApi;
class MaterialEditorPreferences;
class MaterialHierarchyMenu;
class MaterialInstanceWindow;
class MaterialPlatformChoice;
class MaterialPreview;
class MenuFillContext;
class ShellAssetBrowsing;
class ShellExtensions;
class ShellHostProfile;
struct MaterialPlatforms;
struct PanelSelfCheckContext;

// 인스턴스 창이 번역하는 대상이다. 읽지 못한 것은 비었다.
struct MaterialInstanceTargets {
    // 셰이더 오류를 보는 대상이다.
    Optional<material::MaterialTranslationTarget> material{};
    // Platform Stats가 견주는 형식이다.
    SharedPtr<const MaterialPlatforms> platforms{};
};

// MaterialInstance와 MaterialFunctionInstance의 셸
// 등록이다(Docs/Design/MaterialEditor 15.5·15.7절): 에셋 종류(부모 없는 새 인스턴스를 만든다),
// 인스턴스 창, 저장 전 참조 맞춤, 창의 명령과 툴바, 머티리얼·함수와 그 인스턴스의 에셋 메뉴 Create
// ... Instance다. MaterialEditorRegistration이 갖고 부른다. 소유 스레드 전용이다.
//
// 사용 예(MaterialEditorRegistration):
//   (void)instances_.Register({.extensions = shell.extensions, ...}, lease);
//   ... 프레임마다 instances_.Tick();
//   instances_.Release();
class MaterialInstanceRegistration final {
public:
    // Release까지 사는 재료다.
    struct Shell {
        ShellExtensions& extensions;
        AssetKindRegistry& kinds;
        EditorCommands& commands;
        MenuRegistry& menus;
        MaterialEditorPreferences& preferences;
        // 노드 catalog를 준다(처음 부를 때 만든다).
        Delegate<Result<const MaterialCookCatalog*>(NamePool*)> catalog{};
        // 만들기 실패 알림이다(null이면 로그만).
        EditorNotifications* notifications = nullptr;
        // 미리보기 조명을 저장할 모듈이다(없으면 그 창에만 남는다).
        EditorViewportModuleApi* viewports = nullptr;
        const MaterialSettingsOpener* openSettings = nullptr;
        // 번역 대상과 Platform Stats의 형식을 창마다 읽는다.
        Delegate<MaterialInstanceTargets(ShellHostProfile*)> targets{};
        // Platform Stats에서 고른 형식이다.
        MaterialPlatformChoice* platformChoice = nullptr;
    };

    explicit MaterialInstanceRegistration(Allocator& allocator) noexcept;
    ~MaterialInstanceRegistration() noexcept;

    MaterialInstanceRegistration(const MaterialInstanceRegistration&) = delete;
    MaterialInstanceRegistration& operator=(const MaterialInstanceRegistration&) = delete;

    // 모두 올린다. 오류: 두 번 AlreadyExists, 각 등록의 오류(올린 것은 놓는다).
    Result<void> Register(Shell&& shell, ModuleLease lease) noexcept;

    // 모두 놓는다. 열린 인스턴스 창의 내용은 host가 놓는다.
    void Release() noexcept;

    // 열린 창을 갱신한다. 셸 프레임마다 부른다.
    void Tick() noexcept;
    bool NeedsFrames() const noexcept;

    // viewport가 인스턴스 창의 미리보기면 그 미리보기다(아니면 null).
    SharedPtr<MaterialPreview> FindPreview(const EditorPreviewViewport* viewport) const noexcept;

    // 저장 전 hook의 몸체다: 레이어 스택을 덮은 인스턴스의 레이어 참조를 맞춘다. 부모가 없으면
    // 할 일이 없다.
    static Result<void> SyncReferences(const AssetPreSaveArgs& args) noexcept;

private:
    Result<void> RegisterAll(const ModuleLease& lease) noexcept;
    Result<void> RegisterCommands(const ModuleLease& lease) noexcept;
    Result<void> RegisterMenus(const ModuleLease& lease) noexcept;

    Result<AssetEditorContent> Make(const AssetEditorArgs& args) noexcept;
    Result<void> RegisterKinds(const ModuleLease& lease) noexcept;
    // 부모가 없으면 type의 인스턴스를 만든다.
    Result<AssetId> Create(const AssetCreateArgs& args, AssetId parent, TypeId type) noexcept;
    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept;
    // type의 인스턴스를 만드는 줄이다.
    Result<void> FillAssetMenu(ui::MenuBuilder& menu, const MenuFillContext& context,
                               TypeId type) noexcept;
    // 고른 함수의 쓰임에 맞는 줄 이름이다.
    Text FunctionMenuText(Span<const AssetId> parents) noexcept;
    // 툴바의 문맥이 함수 인스턴스의 창인가다.
    bool IsFunctionWindow(const MenuFillContext& context) const noexcept;
    // 고른 에셋이 하나면 에셋 브라우저에서 이름을 짓게 하고, 여럿이면 바로 만들어 보인다(UE).
    void CreateFrom(Span<const AssetId> parents, TypeId type,
                    ShellAssetBrowsing* browsing) noexcept;
    void NotifyCreateFailed(ErrorCode error) noexcept;

    Allocator& allocator_;
    UniquePtr<Shell> shell_;
    // 창의 명령 목록이 함께 쥔다(이 등록이 먼저 부서져도 남는다).
    SharedPtr<ui::CommandSet> commandSet_;
    // 연 창이다(놓인 창은 다음 Make가 치운다).
    Array<WeakPtr<MaterialInstanceWindow>> windows_;
    // Hierarchy 콤보다. 메뉴의 채우기가 가리키므로 menuOwner_보다 오래 산다.
    UniquePtr<MaterialHierarchyMenu> hierarchy_;
    AssetKindToken kind_;
    AssetKindToken functionKind_;
    ShellExtensionToken editor_;
    ShellExtensionToken preSave_;
    CommandSetToken commandsToken_;
    MenuOwnerToken menuOwner_;
    // 이름을 짓는 중인 새 인스턴스다. 만드는 함수가 이 등록을 부른다.
    AssetBrowsingToken naming_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
