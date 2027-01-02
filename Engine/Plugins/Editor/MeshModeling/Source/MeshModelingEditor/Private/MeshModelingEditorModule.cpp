#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshModelingEditorLog.h"
#include "MeshModelingPreferences.h"
#include "MeshModelingToolBar.h"
#include "MeshModelingWindows.h"
#include "MeshModelingWorkers.h"
#include "SkeletalMeshModeling.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorMesh/MeshEditorExtensionToken.h>
#include <EditorMesh/MeshEditorModuleApi.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorModuleApi.h>
#include <MeshModelingEditor/MeshModelingUserSettings.generated.h>
#include <MeshModelingTools/MeshModelingToolsModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

// 메시 도구의 화면 모듈이다(Docs/Design/MeshModeling 4장). 셸과 메시 편집기 뒤에 실린다.
namespace rocks {

namespace {

constexpr StringView ExtensionName = "MeshModeling";

class MeshModelingEditorModule final : public ModuleImplementation {
public:
    // 도구를 켜 두는지를 저장하는 사용자 설정이다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<editor::MeshModelingUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* const shell = Find<editor::EditorShell>(context);
        auto* const inspector = Find<editor::InspectorModuleApi>(context);
        auto* const meshes = Find<editor::MeshEditorModuleApi>(context);
        auto* const tools = Find<editor::MeshModelingToolsModuleApi>(context);
        if (shell == nullptr || inspector == nullptr || meshes == nullptr || tools == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto menus = editor::AddMeshModelingToolBar(shell->Menus(), windows_, context.Lease());
        if (!menus) {
            Log::Error(editor::LogMeshModelingEditor,
                       "The mesh tool buttons could not be registered: {Error}",
                       ErrorCodeName(menus.Error()));
            return Result<void>::Failure(menus.Error());
        }

        menus_ = Move(menus.Value());
        const editor::SkeletalMeshModelingServices services{.tools = &tools->Tools(),
                                                            .workers = &workers_,
                                                            .preferences = &preferences_,
                                                            .windows = &windows_,
                                                            .editors = &inspector->ValueEditors(),
                                                            .layouts = &inspector->ClassLayouts()};
        auto extension = meshes->RegisterSkeletalExtension(
            {.name = ExtensionName,
             .make = Delegate<Result<UniquePtr<editor::MeshEditorExtension>>(
                 Allocator&, editor::MeshEditorHost&)>::
                 CreateLambda(
                     [services](Allocator& allocator, editor::MeshEditorHost& host) noexcept {
                         return editor::SkeletalMeshModeling::Make(allocator, host, services);
                     }),
             .lease = context.Lease()});
        if (!extension) {
            Log::Error(editor::LogMeshModelingEditor,
                       "The mesh tools could not be added to the mesh editor: {Error}",
                       ErrorCodeName(extension.Error()));
            return Result<void>::Failure(extension.Error());
        }

        extension_ = Move(extension.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        extension_.Reset();
        menus_.Reset();
        preferences_.Detach();
    }

private:
    template <class Api>
    static Api* Find(ModuleStartContext& context) noexcept {
        Api* const api = context.Loader().Find<Api>(Api::ModuleName);
        if (api == nullptr) {
            Log::Error(editor::LogMeshModelingEditor, "The mesh tools need the module {Module}",
                       StringView(Api::ModuleName));
        }

        return api;
    }

    // 토큰은 자기가 가리키는 것보다 뒤에 둔다. 켜다가 실패하면 거꾸로 놓인다.
    SystemAllocator allocator_;
    editor::MeshModelingWorkers workers_{allocator_};
    editor::MeshModelingPreferences preferences_;
    editor::MeshModelingWindows windows_{allocator_};
    editor::MenuOwnerToken menus_;
    editor::MeshEditorExtensionToken extension_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::MeshModelingEditorModule, MeshModelingEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, MeshModelingEditor)

#endif // ROCKS_WITH_EDITOR_DATA
