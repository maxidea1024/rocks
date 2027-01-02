#include "EditorThumbnailStage.h"
#include "EditorViewportLog.h"
#include "PreviewSettings/PreviewProfileStore.h"
#include "PreviewSceneMenu.h"
#include "PreviewSettings/PreviewSceneSettingsSetup.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/AssetPreviewSettings.generated.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/EditorViewportSettings.generated.h>
#include <EditorViewport/EditorViewportSettings.h>
#include <EditorViewport/EditorViewportToolbar.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlatformWindow/Clipboard.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <SettingsEditor/SettingsSectionEditing.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Commands.h>

// 재사용 viewport 모듈의 수명 객체다(Docs/Design/RocksStrata 37.11절 1·37.12절 3). Startup이 명령
// 셋 "EditorViewport"를 정의해 셸 명령 등록부에 올리고(부모 Strata.Generic), 에셋 미리보기 툴바
// 메뉴(48.4절 4)와 에셋 썸네일 무대(52.4절 3)를 등록한다. Shutdown이 놓는다.
// EditorViewportModuleApi로 Preview Scene Settings 탭을 만들어 준다(MeshEditor 13.7절 7). 동작은
// viewport를 쓰는 쪽(레벨 viewport 패널)이 자기 명령 목록에 묶는다.
namespace rocks::editor {

namespace {

class EditorViewportModule final : public EditorViewportModuleApi {
public:
    // 에셋 미리보기(Editor branch AssetPreview 절 — 48.3절 STD309)와 viewport 조작·스냅
    // (LevelViewportControls 절 — 42.11절 1) 사용자 설정을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        Result<void> registered = context.RegisterSettings<AssetPreviewSettings>();
        if (registered) {
            registered = context.RegisterSettings<EditorViewportSettings>();
        }

        return registered;
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorViewport, "The editor viewport needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Result<void> defined = DefineEditorViewportCommands(commandSet_);
        const ui::CommandSet* generic = shell->Commands().FindSet(GenericCommandSetName);
        if (defined && generic == nullptr) {
            Log::Error(LogEditorViewport,
                       "The editor viewport commands need the shell command set {Set}",
                       GenericCommandSetName);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (defined) {
            defined = commandSet_.SetParent(generic);
        }

        if (!defined) {
            Log::Error(LogEditorViewport,
                       "The editor viewport commands could not be defined ({Error})",
                       ErrorCodeName(defined.Error()));
            return defined;
        }

        auto token = shell->Commands().RegisterSet(EditorViewportCommandSetName, commandSet_,
                                                   context.Lease());
        if (!token) {
            Log::Error(LogEditorViewport,
                       "The editor viewport commands could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        auto menus = RegisterMenus(shell->Menus(), context);
        if (!menus) {
            Log::Error(LogEditorViewport,
                       "The preview tool bar menu could not be registered ({Error})",
                       ErrorCodeName(menus.Error()));
            return Result<void>::Failure(menus.Error());
        }

        auto stage = shell->Extensions().RegisterAssetThumbnailStage(
            {.make = AssetThumbnailStageMaker::CreateLambda(
                 [](Allocator& allocator, const AssetEditorPreviewArgs& preview) noexcept {
                     return EditorThumbnailStage::Make(allocator, preview);
                 }),
             .lease = context.Lease()});
        if (!stage) {
            Log::Error(LogEditorViewport,
                       "The asset thumbnail stage could not be registered ({Error})",
                       ErrorCodeName(stage.Error()));
            return Result<void>::Failure(stage.Error());
        }

        thumbnailStage_ = Move(stage.Value());
        loader_ = &context.Loader();
        profiles_.Start(PreviewProfileStore::OpenHook::CreateLambda(
            [this](config::ConfigContext& settings) noexcept { return EditProfiles(settings); }));
        commandsToken_ = Move(token.Value());
        menus_ = Move(menus.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        profiles_.Release();
        thumbnailStage_.Reset();
        menus_.Reset();
        commandsToken_.Reset();
        loader_ = nullptr;
    }

    Result<SharedPtr<PreviewSceneSettings>>
    MakePreviewSceneSettings(PreviewSceneSettingsArgs args) noexcept override {
        using Made = Result<SharedPtr<PreviewSceneSettings>>;
        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto element = SharedPtr<PreviewSceneSettings>::TryMake(allocator_, allocator_,
                                                                Move(args.shaper), platform);
        if (!element) {
            return Made::Failure(element.Error());
        }

        PreviewSceneSettingsSetup setup{.commands = args.commands, .scene = Move(args.scene)};
        FindSettings(args.settings, setup);
        if (auto ready = element.Value()->Initialize(Move(setup)); !ready) {
            return Made::Failure(ready.Error());
        }

        return element;
    }

    Result<void> StorePreviewRig(config::ConfigContext& settings,
                                 const PreviewRigState& rig) noexcept override {
        return profiles_.StoreRig(settings, rig);
    }

    Result<void> SelectPreviewProfile(config::ConfigContext& settings,
                                      usize index) noexcept override {
        return profiles_.Select(settings, index);
    }

private:
    using AppendCombos = Result<void> (*)(ui::ToolBarBuilder&, Allocator&,
                                          EditorPreviewViewport&) noexcept;

    static Result<void> AppendViewCombos(ui::ToolBarBuilder& bar, Allocator& allocator,
                                         EditorPreviewViewport& viewport) noexcept {
        // 여기부터 오른쪽 끝에 붙는다.
        bar.AddStretch();
        return AppendEditorViewportViewCombos(bar, allocator, viewport.ToolbarTarget());
    }

    // 프로필 메뉴는 Performance와 Settings 사이다(UE 툴바 순서는 Performance 다음이다).
    static Result<void> AppendSettingsCombos(ui::ToolBarBuilder& bar, Allocator& allocator,
                                             EditorPreviewViewport& viewport) noexcept {
        if (auto added =
                AppendEditorViewportPerformanceCombo(bar, allocator, viewport.ToolbarTarget());
            !added) {
            return added;
        }

        AppendPreviewSceneCombo(bar, viewport);
        return AppendEditorViewportSettingsCombo(bar, allocator, viewport.ToolbarTarget());
    }

    SettingsEditorModuleApi* FindSettingsEditor() const noexcept {
        return loader_ != nullptr
                   ? loader_->Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName)
                   : nullptr;
    }

    // 미리보기 설정 절의 편집 창구를 연다. 오류: 설정 화면 모듈이 없음 NotReady, EditSection의
    // 오류.
    Result<UniquePtr<SettingsSectionEditing>>
    EditProfiles(config::ConfigContext& settings) noexcept {
        SettingsEditorModuleApi* editor = FindSettingsEditor();
        return editor != nullptr
                   ? editor->EditSection(settings, *loader_,
                                         GeneratedType<AssetPreviewSettings>::Id())
                   : Result<UniquePtr<SettingsSectionEditing>>::Failure(ErrorCode::NotReady);
    }

    // 설정 화면·Inspector 모듈에서 탭의 재료를 찾는다. 없으면 까닭을 남기고 비워 둔다(탭은 안내
    // 글을 보인다).
    void FindSettings(config::ConfigContext* settings, PreviewSceneSettingsSetup& setup) noexcept {
        SettingsEditorModuleApi* editor = FindSettingsEditor();
        auto* inspector = loader_ != nullptr
                              ? loader_->Find<InspectorModuleApi>(InspectorModuleApi::ModuleName)
                              : nullptr;
        if (settings == nullptr || editor == nullptr || inspector == nullptr) {
            Log::Warning(LogEditorViewport,
                         "The preview scene settings have no settings screen to edit through");
            return;
        }

        // 실패한 까닭은 설정 화면 모듈이 남긴다.
        if (auto editing = editor->EditSection(*settings, *loader_,
                                               GeneratedType<AssetPreviewSettings>::Id())) {
            setup.editing = Move(editing.Value());
        }

        setup.editors = &inspector->ValueEditors();
        setup.layouts = &inspector->ClassLayouts();
    }

    // 문맥의 viewport로 콤보를 채우는 묶음 하나를 더한다.
    Result<void> AddToolBarSection(MenuRegistry& registry, const MenuOwnerToken& owner,
                                   StringView name, AppendCombos append) noexcept {
        Allocator* memory = &allocator_;
        return registry.AddDynamicSection(
            owner, EditorPreviewToolbarMenuName, {.name = name},
            {.toolBar = ToolBarDynamicFill::CreateLambda(
                 [memory, append, name](ui::ToolBarBuilder& bar,
                                        const MenuFillContext& fill) noexcept -> Result<void> {
                     const auto* context = fill.Find<EditorPreviewViewportContext>();
                     if (context == nullptr || context->viewport == nullptr) {
                         Log::Warning(LogEditorViewport,
                                      "The preview tool bar section has no viewport context; it "
                                      "stays empty");
                         return Result<void>::Success();
                     }

                     bar.BeginSection(name, false);
                     return append(bar, *memory, *context->viewport);
                 })});
    }

    // 미리보기 툴바 메뉴와 공용 콤보 묶음을 등록한다.
    Result<MenuOwnerToken> RegisterMenus(MenuRegistry& registry,
                                         ModuleStartContext& context) noexcept {
        auto owner = registry.CreateOwner(EditorViewportModuleName, context.Lease());
        if (!owner) {
            return owner;
        }

        Result<void> added = registry.RegisterMenu(owner.Value(), EditorPreviewToolbarMenuName,
                                                   {.kind = MenuKind::ToolBar});
        // 묶음이 둘인 까닭은 편집기 묶음이 그 사이에 서기 때문이다(LOD — UE 툴바 순서).
        if (added) {
            added = AddToolBarSection(registry, owner.Value(), EditorPreviewToolbarViewSection,
                                      &AppendViewCombos);
        }

        if (added) {
            added = AddToolBarSection(registry, owner.Value(), EditorPreviewToolbarSettingsSection,
                                      &AppendSettingsCombos);
        }

        if (!added) {
            return Result<MenuOwnerToken>::Failure(added.Error());
        }

        return owner;
    }

    SystemAllocator allocator_;
    ModuleLoader* loader_ = nullptr;
    PreviewProfileStore profiles_{allocator_};
    // 명령 셋이다(등록 토큰보다 먼저 선언 — 토큰이 등록을 푼 뒤 부서진다).
    ui::CommandSet commandSet_{allocator_};
    CommandSetToken commandsToken_;
    MenuOwnerToken menus_;
    ShellExtensionToken thumbnailStage_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorViewportModule, EditorViewport)
