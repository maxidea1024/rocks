#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorProceduralMeshLog.h"
#include "ProceduralMeshDetails.h"

#include <Core/Diagnostics/Log.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 절차 메시 편집 모듈이다(Docs/Design/DynamicMesh 4.7절). Details 배치를 올리고 내린다.
class EditorProceduralMeshModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        inspector_ = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (inspector_ == nullptr) {
            Log::Error(LogEditorProceduralMesh,
                       "The procedural mesh details need the module {Module}",
                       StringView(InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return RegisterProceduralMeshLayout(inspector_->ClassLayouts());
    }

    void Shutdown() noexcept override {
        if (inspector_ != nullptr) {
            (void)inspector_->ClassLayouts().UnregisterOwner(ProceduralMeshLayoutOwner);
        }
    }

private:
    InspectorModuleApi* inspector_ = nullptr;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorProceduralMeshModule, EditorProceduralMesh)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(편집 기능이 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorProceduralMesh)

#endif // ROCKS_WITH_EDITOR_DATA
