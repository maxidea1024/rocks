#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Blend/AnimationBlendRegistration.h"
#include "Composition/AnimationCompositionRegistration.h"
#include "EditorAnimationLog.h"
#include "Graph/AnimationGraphEditorRegistration.h"
#include "Graph/AnimationGraphPreferences.h"
#include "Preview/AnimationSkeletonPreferences.h"
#include "Rig/IkRigRegistration.h"
#include "Timeline/AnimationTimelinePreferences.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EditorAnimation/AnimationGraphUserSettings.generated.h>
#include <EditorAnimation/AnimationTimelineUserSettings.generated.h>
#include <EditorShellApi/EditorShell.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlatformWindow/Clipboard.h>
#include <SkeletonView/SkeletonViewModuleApi.h>

namespace rocks::editor {

namespace {

// 애니메이션 편집기 모듈이다(Docs/Design/AnimationGraph 21.2절). 셸 뒤에 싣는다.
class EditorAnimationModule final : public ModuleImplementation {
public:
    // 타임라인(Docs/Design/AnimationComposition 13.14.5절)과 그래프 창(AnimationGraph 28.3절)의
    // 사용자 설정이다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        auto timeline = context.RegisterSettings<AnimationTimelineUserSettings>();
        return timeline ? context.RegisterSettings<AnimationGraphUserSettings>() : Move(timeline);
    }

    EditorAnimationModule() noexcept
        : blends_(allocator_), graphs_(allocator_), compositions_(allocator_), rigs_(allocator_) {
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

        auto* const skeletonViews =
            context.Loader().Find<SkeletonViewModuleApi>(SkeletonViewModuleApi::ModuleName);
        if (skeletonViews == nullptr) {
            Log::Warning(LogEditorAnimation, "The animation editors have no skeleton view module; "
                                             "the related asset buttons stay off");
        }

        RelatedAssetHistory* const relatedAssets =
            skeletonViews != nullptr ? &skeletonViews->RelatedAssets() : nullptr;
        auto blends =
            blends_.Register({.extensions = shell->Extensions(),
                              .kinds = shell->AssetKinds(),
                              .commands = shell->Commands(),
                              .menus = shell->Menus(),
                              .notifications = shell->Notifications(),
                              .skeletons = skeletonPreferences_,
                              .platform = {.readClipboardText = &platform::ReadClipboardText,
                                           .writeClipboardText = &platform::WriteClipboardText},
                              .viewports = viewports,
                              .relatedAssets = relatedAssets},
                             context.Lease());
        if (!blends) {
            return blends;
        }

        auto graphs = graphs_.Register({.extensions = shell->Extensions(),
                                        .kinds = shell->AssetKinds(),
                                        .commands = shell->Commands(),
                                        .menus = shell->Menus(),
                                        .notifications = shell->Notifications(),
                                        .preferences = graphPreferences_,
                                        .skeletons = skeletonPreferences_,
                                        .viewports = viewports,
                                        .relatedAssets = relatedAssets},
                                       context.Lease());
        if (!graphs) {
            blends_.Release();
            return graphs;
        }

        auto compositions = compositions_.Register(
            {.extensions = shell->Extensions(),
             .kinds = shell->AssetKinds(),
             .commands = shell->Commands(),
             .menus = shell->Menus(),
             .notifications = shell->Notifications(),
             .preferences = timelinePreferences_,
             .skeletons = skeletonPreferences_,
             .platform = {.readClipboardText = &platform::ReadClipboardText,
                          .writeClipboardText = &platform::WriteClipboardText},
             .viewports = viewports,
             .relatedAssets = relatedAssets},
            context.Lease());
        if (!compositions) {
            graphs_.Release();
            blends_.Release();
            return compositions;
        }

        auto rigs =
            rigs_.Register({.extensions = shell->Extensions(),
                            .kinds = shell->AssetKinds(),
                            .commands = shell->Commands(),
                            .menus = shell->Menus(),
                            .notifications = shell->Notifications(),
                            .skeletons = skeletonPreferences_,
                            .platform = {.readClipboardText = &platform::ReadClipboardText,
                                         .writeClipboardText = &platform::WriteClipboardText},
                            .viewports = viewports},
                           context.Lease());
        if (!rigs) {
            compositions_.Release();
            graphs_.Release();
            blends_.Release();
        }

        return rigs;
    }

    void Shutdown() noexcept override {
        rigs_.Release();
        compositions_.Release();
        timelinePreferences_.Detach();
        graphs_.Release();
        graphPreferences_.Detach();
        blends_.Release();
        skeletonPreferences_.Detach();
    }

private:
    SystemAllocator allocator_;
    // 세 편집기의 열린 창이 나눠 쓴다. 등록보다 오래 산다.
    AnimationSkeletonPreferences skeletonPreferences_;
    AnimationBlendRegistration blends_;
    // 열린 그래프 창이 나눠 쓴다. 등록보다 오래 산다.
    AnimationGraphPreferences graphPreferences_;
    AnimationGraphEditorRegistration graphs_;
    // 열린 컴포지션 창이 나눠 쓴다. 등록보다 오래 산다.
    AnimationTimelinePreferences timelinePreferences_;
    AnimationCompositionRegistration compositions_;
    IkRigRegistration rigs_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAnimationModule, EditorAnimation)

#else

// 에디터 데이터가 없는 빌드에는 편집기가 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAnimation)

#endif // ROCKS_WITH_EDITOR_DATA
