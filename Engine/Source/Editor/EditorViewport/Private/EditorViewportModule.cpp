#include "EditorThumbnailStage.h"
#include "EditorViewportLog.h"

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
#include <EditorViewport/EditorViewportToolbar.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Application/Commands.h>

// 재사용 viewport 모듈의 수명 객체다(Docs/Design/RocksStrata 37.11절 1·37.12절 3). Startup이 명령
// 셋 "EditorViewport"를 정의해 셸 명령 등록부에 올리고(부모 Strata.Generic), 에셋 미리보기 툴바
// 메뉴(48.4절 4)와 에셋 썸네일 무대(52.4절 3)를 등록한다. Shutdown이 놓는다.
// 동작은 viewport를 쓰는 쪽(레벨 viewport 패널)이 자기 명령 목록에 묶는다.
namespace rocks::editor {

namespace {

class EditorViewportModule final : public ModuleImplementation {
public:
    // 에셋 미리보기 사용자 설정(Editor branch AssetPreview 절 — 48.3절 STD309)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<AssetPreviewSettings>();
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
        commandsToken_ = Move(token.Value());
        menus_ = Move(menus.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        thumbnailStage_.Reset();
        menus_.Reset();
        commandsToken_.Reset();
    }

private:
    // 미리보기 툴바 메뉴와 공용 콤보 묶음을 등록한다.
    Result<MenuOwnerToken> RegisterMenus(MenuRegistry& registry,
                                         ModuleStartContext& context) noexcept {
        auto owner = registry.CreateOwner(EditorViewportModuleName, context.Lease());
        if (!owner) {
            return owner;
        }

        Result<void> added = registry.RegisterMenu(owner.Value(), EditorPreviewToolbarMenuName,
                                                   {.kind = MenuKind::ToolBar});
        Allocator* memory = &allocator_;
        if (added) {
            added = registry.AddDynamicSection(
                owner.Value(), EditorPreviewToolbarMenuName,
                {.name = EditorPreviewToolbarViewSection},
                {.toolBar = ToolBarDynamicFill::CreateLambda(
                     [memory](ui::ToolBarBuilder& bar,
                              const MenuFillContext& fill) noexcept -> Result<void> {
                         const auto* context = fill.Find<EditorPreviewViewportContext>();
                         if (context == nullptr || context->viewport == nullptr) {
                             Log::Warning(LogEditorViewport,
                                          "The preview tool bar section has no viewport context; "
                                          "it stays empty");
                             return Result<void>::Success();
                         }

                         bar.BeginSection(EditorPreviewToolbarViewSection);
                         return AppendEditorViewportToolbar(bar, *memory,
                                                            context->viewport->ToolbarTarget());
                     })});
        }

        if (!added) {
            return Result<MenuOwnerToken>::Failure(added.Error());
        }

        return owner;
    }

    SystemAllocator allocator_;
    // 명령 셋이다(등록 토큰보다 먼저 선언 — 토큰이 등록을 푼 뒤 부서진다).
    ui::CommandSet commandSet_{allocator_};
    CommandSetToken commandsToken_;
    MenuOwnerToken menus_;
    ShellExtensionToken thumbnailStage_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorViewportModule, EditorViewport)
