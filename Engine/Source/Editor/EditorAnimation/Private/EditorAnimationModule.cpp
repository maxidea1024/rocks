#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Blend/AnimationBlendRegistration.h"
#include "EditorAnimationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorShellApi/EditorShell.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlatformWindow/Clipboard.h>

namespace rocks::editor {

namespace {

// 애니메이션 편집기 모듈이다(Docs/Design/AnimationGraph 21.2절). 셸 뒤에 싣는다.
class EditorAnimationModule final : public ModuleImplementation {
public:
    EditorAnimationModule() noexcept : blends_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorAnimation, "The animation editors need the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return blends_.Register({.extensions = shell->Extensions(),
                                 .kinds = shell->AssetKinds(),
                                 .menus = shell->Menus(),
                                 .notifications = shell->Notifications(),
                                 .platform = {.readClipboardText = &platform::ReadClipboardText,
                                              .writeClipboardText = &platform::WriteClipboardText}},
                                context.Lease());
    }

    void Shutdown() noexcept override {
        blends_.Release();
    }

private:
    SystemAllocator allocator_;
    AnimationBlendRegistration blends_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAnimationModule, EditorAnimation)

#else

// 에디터 데이터가 없는 빌드에는 편집기가 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAnimation)

#endif // ROCKS_WITH_EDITOR_DATA
