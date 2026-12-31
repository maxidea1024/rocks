#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditorLog.h"
#include "FoliageEditorWorldService.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServiceToken.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

// 식생 편집기 모듈의 수명 객체다(Docs/Design/Foliage 11.3절). 셸 뒤에 실린다.
namespace rocks {

namespace {

class FoliageEditorModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogFoliageEditor, "The foliage editor needs the shell module {Module}",
                       StringView(editor::EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto token = service_.Register(shell->WorldServices(), context.Lease());
        if (!token) {
            Log::Error(LogFoliageEditor,
                       "The foliage world service could not be registered: {Error}",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        token_ = Move(token.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        token_.Reset();
    }

private:
    FoliageEditorWorldService service_;
    // 서비스보다 먼저 놓는다.
    editor::EditorWorldServiceToken token_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::FoliageEditorModule, FoliageEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, FoliageEditor)

#endif // ROCKS_WITH_EDITOR_DATA
