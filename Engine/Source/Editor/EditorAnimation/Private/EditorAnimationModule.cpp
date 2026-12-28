#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Blend/AnimationBlendRegistration.h"
#include "EditorAnimationLog.h"
#include "Graph/AnimationGraphEditorRegistration.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorAnimation/AnimationTimelineUserSettings.generated.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlatformWindow/Clipboard.h>

namespace rocks::editor {

namespace {

// 애니메이션 편집기 모듈이다(Docs/Design/AnimationGraph 21.2절). 셸 뒤에 싣는다.
class EditorAnimationModule final : public ModuleImplementation {
public:
    // 타임라인의 사용자 설정이다(Docs/Design/AnimationComposition 13.14.5절).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<AnimationTimelineUserSettings>();
    }

    EditorAnimationModule() noexcept : blends_(allocator_), graphs_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorAnimation, "The animation editors need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto* const viewports =
            context.Loader().Find<EditorViewportModuleApi>(EditorViewportModuleApi::ModuleName);
        if (viewports == nullptr) {
            Log::Warning(LogEditorAnimation,
                         "The animation editors have no viewport module; the preview scene "
                         "settings tab stays off");
        }

        auto blends =
            blends_.Register({.extensions = shell->Extensions(),
                              .kinds = shell->AssetKinds(),
                              .commands = shell->Commands(),
                              .menus = shell->Menus(),
                              .notifications = shell->Notifications(),
                              .platform = {.readClipboardText = &platform::ReadClipboardText,
                                           .writeClipboardText = &platform::WriteClipboardText},
                              .viewports = viewports},
                             context.Lease());
        if (!blends) {
            return blends;
        }

        auto graphs = graphs_.Register({.extensions = shell->Extensions(),
                                        .kinds = shell->AssetKinds(),
                                        .commands = shell->Commands(),
                                        .menus = shell->Menus(),
                                        .notifications = shell->Notifications(),
                                        .viewports = viewports},
                                       context.Lease());
        if (!graphs) {
            blends_.Release();
        }

        return graphs;
    }

    void Shutdown() noexcept override {
        graphs_.Release();
        blends_.Release();
    }

private:
    SystemAllocator allocator_;
    AnimationBlendRegistration blends_;
    AnimationGraphEditorRegistration graphs_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAnimationModule, EditorAnimation)

#else

// 에디터 데이터가 없는 빌드에는 편집기가 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAnimation)

#endif // ROCKS_WITH_EDITOR_DATA
