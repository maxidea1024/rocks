#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorTextureLog.h"
#include "RenderTargetKinds.h"
#include "RenderTargetOutputs.h"
#include "TextureEditorRegistration.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorTexture/TextureEditorSettings.generated.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>

namespace rocks::editor {

namespace {

// 텍스처 편집기 모듈 객체다(Docs/Design/TextureEditor.ko.md 7.3절): Startup이 셸에 텍스처 종류
// 다섯과 편집기·툴바·명령 셋, render target 종류 넷을 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터
// 기능 모듈이다 (EditorMesh 뒤 — StrataFeatureModules).
class EditorTextureModule final : public ModuleImplementation {
public:
    // 텍스처 편집기 사용자 설정(Editor branch TextureEditor 절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<TextureEditorSettings>();
    }

    EditorTextureModule() noexcept
        : registration_(allocator_), renderTargets_(allocator_), outputs_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorTexture, "The texture editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        loader_ = &context.Loader();
        openSettings_ = TextureSettingsOpener::CreateRaw(this, &EditorTextureModule::OpenSettings);
        auto registered = registration_.Register({.extensions = shell->Extensions(),
                                                  .kinds = shell->AssetKinds(),
                                                  .menus = shell->Menus(),
                                                  .commands = shell->Commands(),
                                                  .openSettings = &openSettings_},
                                                 context.Lease());
        if (!registered) {
            return registered;
        }

        auto kinds = renderTargets_.Register(shell->AssetKinds(), shell->Extensions(),
                                             &shell->Notifications(), context.Lease());
        auto outputs = kinds ? outputs_.Register({.extensions = shell->Extensions(),
                                                  .menus = shell->Menus(),
                                                  .notifications = shell->Notifications()},
                                                 context.Lease())
                             : Move(kinds);
        if (!outputs) {
            renderTargets_.Release();
            registration_.Release();
        }

        return outputs;
    }

    void Shutdown() noexcept override {
        outputs_.Release();
        renderTargets_.Release();
        registration_.Release();
    }

private:
    // Editor Preferences의 Texture Editor 절을 연다. 설정 화면 모듈은 이 모듈 뒤에 실릴 수 있어
    // 누를 때 찾는다.
    void OpenSettings(config::ConfigContext& settings) noexcept {
        auto* editor = loader_->Find<SettingsEditorModuleApi>(SettingsEditorModuleApi::ModuleName);
        const Result<void> shown =
            editor != nullptr
                ? editor->ShowSection(settings, GeneratedType<TextureEditorSettings>::Id())
                : Result<void>::Failure(ErrorCode::NotFound);
        if (!shown) {
            Log::Error(LogEditorTexture,
                       "The settings of the texture editor could not be opened ({Error})",
                       ErrorCodeName(shown.Error()));
        }
    }

    SystemAllocator allocator_;
    ModuleLoader* loader_ = nullptr;
    TextureSettingsOpener openSettings_{};
    TextureEditorRegistration registration_;
    RenderTargetKinds renderTargets_;
    RenderTargetOutputs outputs_;
};

} // namespace

} // namespace rocks::editor

// EditorTexture 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorTextureModule, EditorTexture)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(텍스처 편집기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorTexture)

#endif // ROCKS_WITH_EDITOR_DATA
