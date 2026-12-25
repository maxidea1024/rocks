#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMaterialLog.h"
#include "MaterialEditorRegistration.h"
#include "MaterialReferenceCell.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorMaterial/MaterialEditorSettings.generated.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <RenderBase/EngineShaderHost.h>

namespace rocks::editor {

namespace {

// 머티리얼 편집기 모듈 객체다(Docs/Design/MaterialEditor 5.8절 ME1c): Startup이 셸에 Material
// 종류·머티리얼 편집기·저장 전 참조 맞춤을 올리고 Shutdown이 놓는다(셸이 살아 있으면 편집기 그래프
// 세션도 닫는다). 셸 뒤에 싣는 에디터 기능 모듈이다(Inspector·GraphView 뒤 — StrataFeatureModules).
class EditorMaterialModule final : public ModuleImplementation {
public:
    // 머티리얼 편집기 사용자 설정(Editor branch MaterialEditor 절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<MaterialEditorSettings>();
    }

    EditorMaterialModule() noexcept : registration_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorMaterial, "The material editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        inspector_ = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (inspector_ == nullptr) {
            Log::Error(LogEditorMaterial, "The material editor needs the Inspector module {Module}",
                       StringView(InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto cell = RegisterMaterialReferenceCell(inspector_->ValueEditors()); !cell) {
            inspector_ = nullptr;
            Log::Error(LogEditorMaterial,
                       "The material editor could not register its asset reference cell ({Error})",
                       ErrorCodeName(cell.Error()));
            return cell;
        }

        // 없으면 까닭을 남기고, 미리보기 조명은 창마다 따로 둔다.
        auto* viewports =
            context.Loader().Find<EditorViewportModuleApi>(EditorViewportModuleApi::ModuleName);
        if (viewports == nullptr) {
            Log::Warning(LogEditorMaterial,
                         "The preview lighting of the material editor is not saved: the module "
                         "{Module} is missing",
                         StringView(EditorViewportModuleApi::ModuleName));
        }

        auto registered =
            registration_.Register({.extensions = shell->Extensions(),
                                    .kinds = shell->AssetKinds(),
                                    .commands = shell->Commands(),
                                    .menus = shell->Menus(),
                                    .notifications = &shell->Notifications(),
                                    .viewports = viewports,
                                    .shaders = context.Services().Find<render::EngineShaderHost>()},
                                   context.Lease());
        if (!registered) {
            ReleaseCell();
        }

        return registered;
    }

    void Shutdown() noexcept override {
        // 창(세부 보기)을 먼저 놓는다 — 살아 있는 칸이 이 모듈의 코드를 부른다.
        registration_.Release();
        ReleaseCell();
    }

private:
    void ReleaseCell() noexcept {
        if (inspector_ != nullptr) {
            (void)inspector_->ValueEditors().UnregisterOwner(MaterialReferenceCellOwner);
            inspector_ = nullptr;
        }
    }

    SystemAllocator allocator_;
    InspectorModuleApi* inspector_ = nullptr;
    MaterialEditorRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorMaterial 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorMaterialModule, EditorMaterial)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(머티리얼 그래프가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorMaterial)

#endif // ROCKS_WITH_EDITOR_DATA
