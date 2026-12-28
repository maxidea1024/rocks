#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsDetails.h"
#include "SceneMaterialTraits.h"
#include "TerrainVolumeDetails.h"
#include "VirtualTextureDetails.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureStatusDetails.h"
#include "VirtualTextureStatusQueries.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellFrameExtension.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorModuleApi.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RuntimeVirtualTextureGpu.h>

namespace rocks::editor {

namespace {

constexpr StringView VirtualTextureFrameOwner("VirtualTextureEditor");

// 상태 행이 셸에서 알아 오는 것들이다. extensions는 모듈보다 오래 산다.
VirtualTextureStatusQueries MakeStatusQueries(ShellExtensions* extensions) noexcept {
    VirtualTextureStatusQueries queries;
    queries.findTraits = VirtualTextureStatusQueries::FindTraits::CreateLambda(
        [extensions](const SceneMaterialRef& material,
                     material::MaterialShaderTraitsFixed& traits) noexcept {
            const ShellSceneRendering* const scenes = extensions->Scenes();
            return scenes != nullptr && scenes->SceneConnection() != nullptr &&
                   FindSceneMaterialTraits(*scenes->SceneConnection(), material, traits);
        });
    queries.levelRevision = Delegate<uint64()>::CreateLambda([extensions]() noexcept {
        const PanelServices* const services = extensions->Services();
        const WorldDocument* const document = services != nullptr && services->levels != nullptr
                                                  ? services->levels->Document()
                                                  : nullptr;
        return document != nullptr ? document->Revision() : uint64{0};
    });
    queries.drawsVirtualTextures = Delegate<bool()>::CreateLambda([extensions]() noexcept {
        const ShellSceneRendering* const scenes = extensions->Scenes();
        return scenes != nullptr &&
               render::RuntimeVirtualTextureGpu::IsDeviceSupported(scenes->Device()) &&
               render::RendererSystemSettingsFromCVars().virtualTexture.enabled;
    });
    return queries;
}

// 가상 텍스처 편집 모듈이다(Docs/Design/VirtualTexture 9.1절). Inspector 배치를 올리고 내린다.
class VirtualTextureEditorModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        auto* inspector = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (shell == nullptr || inspector == nullptr) {
            Log::Error(LogVirtualTextureEditor,
                       "The virtual texture editor needs the module {Module}",
                       StringView(shell == nullptr ? EditorShell::ModuleName
                                                   : InspectorModuleApi::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto details = SharedPtr<BoundsDetails>::TryMake(
            VirtualTextureEditorAllocator(), VirtualTextureEditorAllocator(),
            shell->WorldServices(), shell->Notifications());
        auto added = details ? details.Value()->Register(inspector->ClassLayouts())
                             : Result<void>::Failure(details.Error());
        if (!added) {
            Log::Error(LogVirtualTextureEditor,
                       "The bounds details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            return added;
        }

        boundsDetails_ = Move(details.Value());
        auto terrainDetails = SharedPtr<TerrainVolumeDetails>::TryMake(
            VirtualTextureEditorAllocator(), VirtualTextureEditorAllocator(),
            shell->WorldServices(), shell->Notifications());
        ShellExtensions* const extensions = &shell->Extensions();
        auto isTryoutInProgress =
            TerrainVolumeDetails::IsTryoutInProgress::CreateLambda([extensions]() noexcept {
                const PanelServices* const services = extensions->Services();
                return services != nullptr && services->tryout != nullptr &&
                       services->tryout->IsTryoutInProgress();
            });
        added = terrainDetails ? terrainDetails.Value()->Register(inspector->ClassLayouts(),
                                                                  Move(isTryoutInProgress))
                               : Result<void>::Failure(terrainDetails.Error());
        if (!added) {
            Log::Error(LogVirtualTextureEditor,
                       "The terrain volume details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            Shutdown();
            return added;
        }

        terrainDetails_ = Move(terrainDetails.Value());
        added =
            textureDetails_.Register(inspector->ClassLayouts(),
                                     VirtualTextureInfoRows::FindDevice::CreateLambda(
                                         [extensions]() noexcept -> const graphics::Device* {
                                             const ShellSceneRendering* const scenes =
                                                 extensions->Scenes();
                                             return scenes != nullptr ? &scenes->Device() : nullptr;
                                         }));
        if (!added) {
            Log::Error(LogVirtualTextureEditor,
                       "The virtual texture details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            Shutdown();
            return added;
        }

        auto statusDetails = SharedPtr<VirtualTextureStatusDetails>::TryMake(
            VirtualTextureEditorAllocator(), shell->WorldServices(), MakeStatusQueries(extensions));
        added = statusDetails ? statusDetails.Value()->Register(inspector->ClassLayouts())
                              : Result<void>::Failure(statusDetails.Error());
        if (!added) {
            Log::Error(LogVirtualTextureEditor,
                       "The virtual texture status details could not be registered: {Error}",
                       ErrorCodeName(added.Error()));
            Shutdown();
            return added;
        }

        statusDetails_ = Move(statusDetails.Value());
        auto frame = shell->Extensions().RegisterFrameExtension(
            {.owner = VirtualTextureFrameOwner,
             .update = Delegate<void()>::CreateRaw(statusDetails_.Get(),
                                                   &VirtualTextureStatusDetails::Tick),
             .needsFrames = Delegate<bool()>::CreateRaw(statusDetails_.Get(),
                                                        &VirtualTextureStatusDetails::NeedsFrames),
             .lease = context.Lease()});
        if (!frame) {
            Log::Error(LogVirtualTextureEditor,
                       "The virtual texture status rows could not be updated every frame: {Error}",
                       ErrorCodeName(frame.Error()));
            Shutdown();
            return Result<void>::Failure(frame.Error());
        }

        statusFrame_ = Move(frame.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        statusFrame_.Reset();
        if (statusDetails_) {
            statusDetails_->Unregister();
            statusDetails_.Reset();
        }

        textureDetails_.Unregister();
        if (terrainDetails_) {
            terrainDetails_->Unregister();
            terrainDetails_.Reset();
        }

        if (boundsDetails_) {
            boundsDetails_->Unregister();
            boundsDetails_.Reset();
        }
    }

private:
    SharedPtr<BoundsDetails> boundsDetails_;
    SharedPtr<TerrainVolumeDetails> terrainDetails_;
    VirtualTextureDetails textureDetails_;
    SharedPtr<VirtualTextureStatusDetails> statusDetails_;
    ShellExtensionToken statusFrame_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::VirtualTextureEditorModule, VirtualTextureEditor)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(편집 기능이 없다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, VirtualTextureEditor)

#endif // ROCKS_WITH_EDITOR_DATA
