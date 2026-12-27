#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorInputActionsLog.h"
#include "InputEditorRegistration.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 입력 액션 편집기 모듈 객체다(Docs/Design/InputActions/09-Editor.ko.md 9.2절): Startup이 셸에
// 종류·만들기·창·메뉴를 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터 기능
// 모듈이다(StrataFeatureModules).
class EditorInputActionsModule final : public ModuleImplementation {
public:
    EditorInputActionsModule() noexcept : registration_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorInputActions, "The input editors need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return registration_.Register({.extensions = shell->Extensions(),
                                       .kinds = shell->AssetKinds(),
                                       .menus = shell->Menus(),
                                       .notifications = shell->Notifications()},
                                      context.Lease());
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

private:
    SystemAllocator allocator_;
    InputEditorRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorInputActions 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorInputActionsModule, EditorInputActions)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(편집기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorInputActions)

#endif // ROCKS_WITH_EDITOR_DATA
