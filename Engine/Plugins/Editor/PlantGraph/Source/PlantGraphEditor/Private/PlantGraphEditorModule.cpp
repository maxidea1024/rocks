#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphEditorLog.h"
#include "Window/PlantGraphRegistration.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::plant {

namespace {

// 식물 그래프 편집기 모듈이다(Docs/Design/Foliage 21장). 셸 뒤에 실린다.
class PlantGraphEditorModule final : public ModuleImplementation {
public:
    PlantGraphEditorModule() noexcept : registration_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogPlantGraphEditor,
                       "The plant graph editor needs the shell module {Module}",
                       StringView(editor::EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto* viewports = context.Loader().Find<editor::EditorViewportModuleApi>(
            editor::EditorViewportModuleApi::ModuleName);
        if (viewports == nullptr) {
            Log::Warning(LogPlantGraphEditor,
                         "The plant graph editor has no Preview Scene Settings tab because the "
                         "module {Module} is not loaded",
                         StringView(editor::EditorViewportModuleApi::ModuleName));
        }

        return registration_.Register({.extensions = shell->Extensions(),
                                       .kinds = shell->AssetKinds(),
                                       .commands = shell->Commands(),
                                       .menus = shell->Menus(),
                                       .notifications = shell->Notifications(),
                                       .viewports = viewports},
                                      context.Lease());
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

private:
    SystemAllocator allocator_;
    PlantGraphRegistration registration_;
};

} // namespace

} // namespace rocks::plant

ROCKS_IMPLEMENT_MODULE(rocks::plant::PlantGraphEditorModule, PlantGraphEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PlantGraphEditor)

#endif // ROCKS_WITH_EDITOR_DATA
