#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "LevelMeshBatchingEditorLog.h"
#include "MeshBatchCommands.h"
#include "MeshBatchMenus.h"
#include "ShellMeshBatchPrompts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 레벨 메시 묶기 메뉴 모듈이다(Docs/Design/RocksStrata 58장). Startup이 셸 메뉴에 묶음을 더하고
// Shutdown이 뺀다. 셸 뒤에 싣는 에디터 기능 모듈이다(StrataFeatureModules).
class LevelMeshBatchingEditorModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogLevelMeshBatchingEditor,
                       "The mesh batch menus need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ShellExtensions* extensions = &shell->Extensions();
        auto prompts = UniquePtr<ShellMeshBatchPrompts>::TryMake(allocator_, *extensions);
        if (!prompts) {
            return Result<void>::Failure(prompts.Error());
        }

        prompts_ = Move(prompts.Value());
        auto commands = SharedPtr<MeshBatchCommands>::TryMake(
            allocator_, allocator_,
            MeshBatchCommands::ServicesSource::CreateLambda(
                [extensions]() noexcept { return extensions->Services(); }),
            shell->Notifications(), *prompts_);
        if (!commands) {
            return Result<void>::Failure(commands.Error());
        }

        commands_ = Move(commands.Value());
        auto menus = RegisterMeshBatchMenus(shell->Menus(), *commands_, context.Lease());
        if (!menus) {
            Log::Error(LogLevelMeshBatchingEditor,
                       "The mesh batch menus could not be registered ({Error})",
                       ErrorCodeName(menus.Error()));
            return Result<void>::Failure(menus.Error());
        }

        menus_ = Move(menus.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        menus_.Reset();
        commands_.Reset();
        prompts_.Reset();
    }

private:
    SystemAllocator allocator_;
    UniquePtr<ShellMeshBatchPrompts> prompts_;
    SharedPtr<MeshBatchCommands> commands_;
    MenuOwnerToken menus_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::LevelMeshBatchingEditorModule, LevelMeshBatchingEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(메뉴가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, LevelMeshBatchingEditor)

#endif // ROCKS_WITH_EDITOR_DATA
