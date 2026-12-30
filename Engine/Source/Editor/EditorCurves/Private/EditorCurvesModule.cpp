#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCellRegistration.h"
#include "EditorCurvesLog.h"

#include <Core/Diagnostics/Log.h>
#include <Inspector/InspectorModuleApi.h>
#include <Inspector/InspectorValueEditors.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 곡선 값 칸 모듈이다(Docs/Design/RocksStrata 29.8절 ST6d23, STD417). Inspector에 칸을 올리고
// 내린다.
class EditorCurvesModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* inspector = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (inspector == nullptr) {
            Log::Error(LogEditorCurves, "The curve cells need the module {Module}",
                       StringView(InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto registered = RegisterCurveCells(inspector->ValueEditors()); !registered) {
            Log::Error(LogEditorCurves, "The curve cells could not be registered ({Error})",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        inspector_ = inspector;
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (inspector_ != nullptr) {
            (void)inspector_->ValueEditors().UnregisterOwner(CurveCellOwner);
            inspector_ = nullptr;
        }
    }

private:
    InspectorModuleApi* inspector_ = nullptr;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorCurvesModule, EditorCurves)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(칸이 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorCurves)

#endif // ROCKS_WITH_EDITOR_DATA
