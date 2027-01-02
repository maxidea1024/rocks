#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Assets/FoliageAssetRegistration.h"
#include "Details/FoliageTypeLayouts.h"
#include "Details/FoliageVolumeLayout.h"
#include "FoliageEditorLog.h"
#include "FoliageEditorWorldService.h"
#include "Mode/FoliageEditCommands.h"
#include "Mode/FoliageEditorMode.h"
#include "Volumes/FoliageVolumeCommands.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageEditor/FoliageEditorUserSettings.generated.h>
#include <Inspector/InspectorModuleApi.h>
#include <LevelEditor/LevelEditorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <UiFramework/Application/Commands.h>

// 식생 편집기 모듈의 수명 객체다(Docs/Design/Foliage 11.3절, 11.7절). 셸과 레벨 편집기 뒤에
// 실린다.
namespace rocks {

namespace {

class FoliageEditorModule final : public ModuleImplementation {
public:
    // 붓의 값과 Ctrl의 규칙을 저장하는 사용자 설정이다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<FoliageEditorUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogFoliageEditor, "The foliage editor needs the shell module {Module}",
                       StringView(editor::EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto* levelEditor = context.Loader().Find<editor::LevelEditorModuleApi>(
            editor::LevelEditorModuleApi::ModuleName);
        if (levelEditor == nullptr) {
            Log::Error(LogFoliageEditor, "The foliage editor needs the module {Module}",
                       StringView(editor::LevelEditorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto registered = RegisterCommands(*shell, context); !registered) {
            Log::Error(LogFoliageEditor, "The foliage commands could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        const FoliageAssetRegistration::Shell assets{.kinds = shell->AssetKinds(),
                                                     .menus = shell->Menus(),
                                                     .extensions = shell->Extensions(),
                                                     .notifications = shell->Notifications()};
        if (auto registered = assets_.Register(assets, context.Lease()); !registered) {
            Log::Error(LogFoliageEditor, "The foliage assets could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        auto* inspector = context.Loader().Find<editor::InspectorModuleApi>(
            editor::InspectorModuleApi::ModuleName);
        if (inspector == nullptr) {
            Log::Error(LogFoliageEditor, "The foliage editor needs the module {Module}",
                       StringView(editor::InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto registered =
                layouts_.Register(inspector->ClassLayouts(), service_, shell->Notifications());
            !registered) {
            Log::Error(LogFoliageEditor, "The foliage details could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = volumeLayout_.Register(inspector->ClassLayouts(), service_);
            !registered) {
            Log::Error(LogFoliageEditor,
                       "The foliage volume details could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        if (auto registered = volumeCommands_.Register(shell->Extensions(), shell->Commands(),
                                                       commandSet_, service_, context.Lease());
            !registered) {
            Log::Error(LogFoliageEditor,
                       "The foliage volume commands could not be registered: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        auto serviceToken = service_.Register(shell->WorldServices(), context.Lease());
        if (!serviceToken) {
            Log::Error(LogFoliageEditor,
                       "The foliage world service could not be registered: {Error}",
                       ErrorCodeName(serviceToken.Error()));
            return Result<void>::Failure(serviceToken.Error());
        }

        serviceToken_ = Move(serviceToken.Value());
        auto modeToken = RegisterFoliageEditorMode(levelEditor->Modes(), service_, context.Lease());
        if (!modeToken) {
            Log::Error(LogFoliageEditor, "The foliage mode could not be registered: {Error}",
                       ErrorCodeName(modeToken.Error()));
            return Result<void>::Failure(modeToken.Error());
        }

        modeToken_ = Move(modeToken.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        // 모드가 서비스와 명령을 쓴다.
        modeToken_.Reset();
        volumeCommands_.Release();
        volumeLayout_.Release();
        layouts_.Release();
        serviceToken_.Reset();
        assets_.Release();
        commandsToken_.Reset();
    }

private:
    Result<void> RegisterCommands(editor::EditorShell& shell,
                                  ModuleStartContext& context) noexcept {
        if (auto defined = DefineFoliageEditCommands(commandSet_); !defined) {
            return defined;
        }

        auto token =
            shell.Commands().RegisterSet(FoliageEditCommandSetName, commandSet_, context.Lease());
        if (!token) {
            return Result<void>::Failure(token.Error());
        }

        commandsToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    // 토큰은 자기가 가리키는 것보다 뒤에 둔다. 켜다가 실패하면 거꾸로 놓인다.
    ui::CommandSet commandSet_{FoliageAllocator()};
    editor::CommandSetToken commandsToken_;
    FoliageAssetRegistration assets_;
    FoliageEditorWorldService service_;
    FoliageTypeLayouts layouts_;
    FoliageVolumeLayout volumeLayout_;
    FoliageVolumeCommands volumeCommands_;
    editor::EditorWorldServiceToken serviceToken_;
    editor::EditorModeToken modeToken_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::FoliageEditorModule, FoliageEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, FoliageEditor)

#endif // ROCKS_WITH_EDITOR_DATA
