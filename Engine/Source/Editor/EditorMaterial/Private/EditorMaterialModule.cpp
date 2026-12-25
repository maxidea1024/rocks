#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMaterialLog.h"
#include "MaterialEditorRegistration.h"
#include "MaterialParameterEdits.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorMaterial/EditorMaterialModuleApi.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 머티리얼 편집기 모듈 객체다(Docs/Design/MaterialEditor 5.8절 ME1c): Startup이 셸에 Material
// 종류·머티리얼 편집기·저장 전 참조 맞춤을 올리고 Shutdown이 놓는다(셸이 살아 있으면 편집기 그래프
// 세션도 닫는다). 셸 뒤에 싣는 에디터 기능 모듈이다(Inspector·GraphView 뒤 — StrataFeatureModules).
class EditorMaterialModule final : public EditorMaterialModuleApi {
public:
    EditorMaterialModule() noexcept
        : registration_(allocator_),
          parameters_(allocator_,
                      {.graphs = Delegate<GraphEditing*()>::CreateLambda(
                           [this]() noexcept { return registration_.Graphs(); }),
                       .nodeTypes = Delegate<Result<nodegraph::NodeTypeRegistry*>()>::CreateLambda(
                           [this]() noexcept { return registration_.NodeTypes(); })}) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorMaterial, "The material editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return registration_.Register({.extensions = shell->Extensions(),
                                       .kinds = shell->AssetKinds(),
                                       .commands = shell->Commands(),
                                       .menus = shell->Menus(),
                                       .notifications = &shell->Notifications()},
                                      context.Lease());
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

    MaterialParameterEditor& ParameterEditor() noexcept override {
        return parameters_;
    }

private:
    SystemAllocator allocator_;
    MaterialEditorRegistration registration_;
    MaterialParameterEdits parameters_;
};

} // namespace

} // namespace rocks::editor

// EditorMaterial 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorMaterialModule, EditorMaterial)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(머티리얼 그래프가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorMaterial)

#endif // ROCKS_WITH_EDITOR_DATA
