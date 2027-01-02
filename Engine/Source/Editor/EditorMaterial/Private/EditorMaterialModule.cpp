#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorMaterialLog.h"
#include "MaterialEditorCVars.h"
#include "MaterialEditorRegistration.h"
#include "MaterialMaskCell.h"
#include "MaterialParameterEdits.h"
#include "MaterialReferenceCell.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorMaterial/EditorMaterialModuleApi.h>
#include <EditorMaterial/MaterialBakery.h>
#include <EditorMaterial/MaterialEditorSettings.generated.h>
#include <EditorMaterial/MaterialFavoriteSettings.generated.h>
#include <EditorMaterial/MaterialPlatformStatsSettings.generated.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <RenderBase/EngineShaderHost.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>

namespace rocks::editor {

namespace {

// 머티리얼 편집기 모듈 객체다(Docs/Design/MaterialEditor 5.8절 ME1c): Startup이 셸에 Material
// 종류·머티리얼 편집기·저장 전 참조 맞춤을 올리고 Shutdown이 놓는다(셸이 살아 있으면 편집기 그래프
// 세션도 닫는다). 셸 뒤에 싣는 에디터 기능 모듈이다(Inspector·GraphView 뒤 — StrataFeatureModules).
class EditorMaterialModule final : public EditorMaterialModuleApi {
public:
    // 머티리얼 편집기 CVar와 사용자 설정(Editor branch MaterialEditor·MaterialFavorites·
    // MaterialPlatformStats 절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        Result<void> registered = RegisterMaterialEditorCVars(context);
        if (registered) {
            registered = context.RegisterSettings<MaterialEditorSettings>();
        }

        if (registered) {
            registered = context.RegisterSettings<MaterialFavoriteSettings>();
        }

        return registered ? context.RegisterSettings<MaterialPlatformStatsSettings>()
                          : Move(registered);
    }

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

        if (auto cell = RegisterMaterialMaskCell(inspector_->ValueEditors()); !cell) {
            ReleaseCell();
            Log::Error(LogEditorMaterial,
                       "The material editor could not register its component mask cell ({Error})",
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

        loader_ = &context.Loader();
        openSettings_ =
            MaterialSettingsOpener::CreateRaw(this, &EditorMaterialModule::OpenSettings);
        auto registered =
            registration_.Register({.extensions = shell->Extensions(),
                                    .kinds = shell->AssetKinds(),
                                    .commands = shell->Commands(),
                                    .menus = shell->Menus(),
                                    .notifications = &shell->Notifications(),
                                    .viewports = viewports,
                                    .shaders = context.Services().Find<render::EngineShaderHost>(),
                                    .openSettings = &openSettings_},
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

    MaterialParameterEditor& ParameterEditor() noexcept override {
        return parameters_;
    }

    Result<SharedPtr<MaterialBakery>> MakeBakery(const AssetEditorArgs& args) noexcept override {
        return registration_.MakeBakery(args);
    }

private:
    // Editor Preferences의 Material Editor 절을 연다. 설정 화면 모듈은 이 모듈 뒤에 실릴 수 있어
    // 누를 때 찾는다.
    void OpenSettings(config::ConfigContext& settings) noexcept {
        auto* editor = loader_->Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName);
        const Result<void> shown =
            editor != nullptr
                ? editor->ShowSection(settings, GeneratedType<MaterialEditorSettings>::Id())
                : Result<void>::Failure(ErrorCode::NotFound);
        if (!shown) {
            Log::Error(LogEditorMaterial,
                       "The settings of the material editor could not be opened ({Error})",
                       ErrorCodeName(shown.Error()));
        }
    }

    void ReleaseCell() noexcept {
        if (inspector_ != nullptr) {
            (void)inspector_->ValueEditors().UnregisterOwner(MaterialReferenceCellOwner);
            inspector_ = nullptr;
        }
    }

    SystemAllocator allocator_;
    ModuleLoader* loader_ = nullptr;
    MaterialSettingsOpener openSettings_{};
    InspectorModuleApi* inspector_ = nullptr;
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
