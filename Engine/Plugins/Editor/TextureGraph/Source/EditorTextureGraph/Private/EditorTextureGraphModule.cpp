#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorTextureGraphLog.h"
#include "TextureGraphEditorRegistration.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorMaterial/EditorMaterialModuleApi.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 텍스처 그래프 편집기 모듈 객체다(Docs/Design/TextureGraph.ko.md 7장): Startup이 셸에 에셋 종류와
// 편집기를 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터 기능 모듈이다(StrataFeatureModules).
class EditorTextureGraphModule final : public ModuleImplementation {
public:
    EditorTextureGraphModule() noexcept : registration_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorTextureGraph,
                       "The texture graph editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 없으면 머티리얼 노드만 계산하지 못한다.
        auto* materials =
            context.Loader().Find<EditorMaterialModuleApi>(EditorMaterialModuleApi::ModuleName);
        return registration_.Register({.extensions = shell->Extensions(),
                                       .kinds = shell->AssetKinds(),
                                       .commands = shell->Commands(),
                                       .menus = shell->Menus(),
                                       .notifications = shell->Notifications(),
                                       .materials = materials},
                                      context.Lease());
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

private:
    SystemAllocator allocator_;
    TextureGraphEditorRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorTextureGraph 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorTextureGraphModule, EditorTextureGraph)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(편집기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorTextureGraph)

#endif // ROCKS_WITH_EDITOR_DATA
