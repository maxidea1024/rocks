#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorAudioLog.h"
#include "AudioEditorRegistration.h"
#include "SoundArrayElementCell.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorAudio/AudioInspectorUserSettings.generated.h>
#include <EditorAudio/AudioInspectorUserSettings.h>
#include <EditorAudio/SoundGraphEditorUserSettings.generated.h>
#include <EditorAudio/SoundGraphEditorUserSettings.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 오디오 에디터 모듈 객체다(Docs/Design/AudioSystem 3.60.5절): Startup이 셸에 오디오 에셋 종류,
// 미리듣기, SoundGraph 편집기를 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터 기능
// 모듈이다(StrataFeatureModules).
class EditorAudioModule final : public ModuleImplementation {
public:
    EditorAudioModule() noexcept : registration_(allocator_) {
    }

    // SoundGraph 편집기와 Audio Inspector의 사용자 설정을 등록한다(3.60b.5·3.61.5절).
    // HostSettings가 Startup보다 먼저 부른다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto registered = context.RegisterSettings<SoundGraphEditorUserSettings>();
            !registered) {
            return registered;
        }

        return context.RegisterSettings<AudioInspectorUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorAudio, "The audio editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        inspector_ = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (inspector_ == nullptr) {
            Log::Error(LogEditorAudio, "The audio editor needs the Inspector module {Module}",
                       StringView(InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto cell = RegisterSoundArrayElementCell(inspector_->ValueEditors()); !cell) {
            inspector_ = nullptr;
            Log::Error(LogEditorAudio,
                       "The audio editor could not register its array element cell ({Error})",
                       ErrorCodeName(cell.Error()));
            return cell;
        }

        auto registered = registration_.Register({.extensions = shell->Extensions(),
                                                  .kinds = shell->AssetKinds(),
                                                  .commands = shell->Commands(),
                                                  .menus = shell->Menus(),
                                                  .notifications = shell->Notifications(),
                                                  .modules = context.Loader()},
                                                 context.Lease());
        if (!registered) {
            ReleaseCell();
        }

        return registered;
    }

    void Shutdown() noexcept override {
        registration_.Release();
        ReleaseCell();
    }

private:
    void ReleaseCell() noexcept {
        if (inspector_ != nullptr) {
            (void)inspector_->ValueEditors().UnregisterOwner(SoundArrayElementCellOwner);
            inspector_ = nullptr;
        }
    }

    SystemAllocator allocator_;
    InspectorModuleApi* inspector_ = nullptr;
    AudioEditorRegistration registration_;
};

} // namespace

} // namespace rocks::editor

// EditorAudio 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAudioModule, EditorAudio)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(미리듣기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAudio)

#endif // ROCKS_WITH_EDITOR_DATA
