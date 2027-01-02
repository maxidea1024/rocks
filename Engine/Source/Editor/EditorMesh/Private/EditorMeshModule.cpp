#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMeshLog.h"
#include "MeshEditorCVars.h"
#include "MeshEditorRegistration.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorMaterial/EditorMaterialModuleApi.h>
#include <EditorMesh/ClothEditSettings.generated.h>
#include <EditorMesh/ClothEditSettings.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <EditorMesh/MeshEditorModuleApi.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <Inspector/InspectorModuleApi.h>
#include <MeshTools/Import/MeshFileReaderRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <SkeletonView/SkeletonViewModuleApi.h>

namespace rocks::editor {

namespace {

// 메시 편집기 모듈 객체다(Docs/Design/MeshEditor 6.2절 MX1): Startup이 셸에 StaticMesh·SkeletalMesh
// 종류와 편집기 둘·명령 셋 둘을 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터 기능 모듈이다
// (EditorMaterial 뒤 — StrataFeatureModules).
class EditorMeshModule final : public MeshEditorModuleApi {
public:
    EditorMeshModule() noexcept : registration_(allocator_) {
    }

    // 메시 편집기 CVar(덧씌움 줄 — Docs/Design/MeshEditor 8.3절 5)와 천 칠하기 사용자 설정(14.6절
    // 3), 천 편집 프로젝트 설정(15.4절 3)을 올린다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = RegisterMeshEditorCVars(context); !registered) {
            return registered;
        }

        if (auto registered = context.RegisterSettings<ClothPaintSettings>(); !registered) {
            return registered;
        }

        return context.RegisterSettings<ClothEditSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorMesh, "The mesh editors need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 형식은 임포터 플러그인이 올린다. 나중에 올리는 것도 같은 등록부에 보인다.
        const MeshFileReaderRegistry* readers = context.Services().Find<MeshFileReaderRegistry>();
        if (readers == nullptr) {
            Log::Warning(LogEditorMesh,
                         "The mesh editors have no mesh file readers; LOD import stays off");
        }

        auto* viewports =
            context.Loader().Find<EditorViewportModuleApi>(EditorViewportModuleApi::ModuleName);
        if (viewports == nullptr) {
            Log::Warning(LogEditorMesh,
                         "The mesh editors have no viewport module; the preview scene settings "
                         "tab stays off");
        }

        auto& loader = context.Loader();
        auto* materials = loader.Find<EditorMaterialModuleApi>(EditorMaterialModuleApi::ModuleName);
        if (materials == nullptr) {
            Log::Warning(LogEditorMesh, "The mesh editors have no material editor module; "
                                        "Find/Replace cannot change material parameters");
        }

        const MeshSettingsServices settingsServices{
            .settings = loader.Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName),
            .inspector = loader.Find<InspectorModuleApi>(InspectorModuleApi::ModuleName),
            .modules = &loader};
        if (settingsServices.settings == nullptr || settingsServices.inspector == nullptr) {
            Log::Warning(LogEditorMesh,
                         "The mesh editors have no settings screen module; the cloth paint "
                         "settings and skeleton view options stay off");
        }

        auto* skeletons = loader.Find<SkeletonViewModuleApi>(SkeletonViewModuleApi::ModuleName);
        if (skeletons == nullptr) {
            Log::Warning(LogEditorMesh, "The mesh editors have no skeleton view module; the "
                                        "related asset buttons stay off");
        }

        return registration_.Register(
            {.extensions = shell->Extensions(),
             .kinds = shell->AssetKinds(),
             .commands = shell->Commands(),
             .menus = shell->Menus(),
             .readers = readers,
             .viewports = viewports,
             .materialParameters = materials != nullptr ? &materials->ParameterEditor() : nullptr,
             .settingsServices = settingsServices,
             .notifications = &shell->Notifications(),
             .relatedAssets = skeletons != nullptr ? &skeletons->RelatedAssets() : nullptr},
            context.Lease());
    }

    Result<MeshEditorExtensionToken>
    RegisterSkeletalExtension(MeshEditorExtensionDesc&& desc) noexcept override {
        return registration_.MeshExtensions().Register(Move(desc));
    }

    void Shutdown() noexcept override {
        registration_.Release();
    }

private:
    SystemAllocator allocator_;
    MeshEditorRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorMesh 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorMeshModule, EditorMesh)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(메시 편집기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorMesh)

#endif // ROCKS_WITH_EDITOR_DATA
