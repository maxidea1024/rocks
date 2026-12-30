#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorThumbnailsLog.h"
#include "EditorThumbnailsRegistration.h"

#include <Core/Diagnostics/Log.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 전용 편집기 모듈이 없는 에셋 종류의 썸네일을 셸에 올리는 모듈이다(Docs/Design/RocksStrata 52.4절
// 12). 셸 뒤에 싣는 에디터 기능 모듈이다(StrataFeatureModules).
class EditorThumbnailsModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorThumbnails, "The asset thumbnails need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return registration_.Register(shell->Extensions(), context.Lease());
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

private:
    EditorThumbnailsRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorThumbnails 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorThumbnailsModule, EditorThumbnails)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(썸네일이 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorThumbnails)

#endif // ROCKS_WITH_EDITOR_DATA
