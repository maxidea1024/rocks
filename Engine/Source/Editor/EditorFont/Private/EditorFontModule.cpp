#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorFontLog.h"
#include "FontEditorRegistration.h"
#include "TextRenderDetails.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFont/FontEditorSettings.generated.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

// 글꼴 편집기 모듈 객체다(Docs/Design/Font 17.3절): Startup이 셸에 글꼴 종류와 편집기를,
// Inspector에 월드 글자의 배치(18.9절)를 올리고 Shutdown이 놓는다. 셸 뒤에 싣는 에디터 기능
// 모듈이다(EditorTexture 뒤 — StrataFeatureModules).
class EditorFontModule final : public ModuleImplementation {
public:
    // 글꼴 편집기 사용자 설정(Editor branch FontEditor 절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<FontEditorSettings>();
    }

    EditorFontModule() noexcept : registration_(allocator_) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorFont, "The font editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto* inspector = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (inspector == nullptr) {
            Log::Error(LogEditorFont, "The font editor needs the module {Module}",
                       StringView(InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto laidOut = RegisterTextRenderLayout(inspector->ClassLayouts()); !laidOut) {
            return laidOut;
        }

        auto registered = registration_.Register({.extensions = shell->Extensions(),
                                                  .kinds = shell->AssetKinds(),
                                                  .menus = shell->Menus(),
                                                  .commands = shell->Commands(),
                                                  .notifications = &shell->Notifications()},
                                                 context.Lease());
        if (!registered) {
            (void)inspector->ClassLayouts().UnregisterOwner(TextRenderLayoutOwner);
            return registered;
        }

        inspector_ = inspector;
        return registered;
    }

    void Shutdown() noexcept override {
        registration_.Release();
        if (inspector_ != nullptr) {
            (void)inspector_->ClassLayouts().UnregisterOwner(TextRenderLayoutOwner);
            inspector_ = nullptr;
        }
    }

private:
    SystemAllocator allocator_;
    FontEditorRegistration registration_;
    InspectorModuleApi* inspector_ = nullptr;
};

} // namespace

} // namespace rocks::editor

// EditorFont 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorFontModule, EditorFont)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(글꼴 편집기가 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorFont)

#endif // ROCKS_WITH_EDITOR_DATA
