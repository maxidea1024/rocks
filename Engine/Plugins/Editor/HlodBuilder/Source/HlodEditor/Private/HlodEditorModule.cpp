#include "BakeHlodCommand.h"
#include "BakeHlodInputs.h"
#include "HlodEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHook.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/CommandletExtension.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <EditorShellApi/EditorShell.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <HlodBuild/CheckHlodLayerBeforeSave.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks {

namespace {

// bake-hlod와 층 에셋의 저장 전 검사를 셸에 등록한다.
class HlodEditorModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<editor::EditorShell>(editor::EditorShell::ModuleName);
        // 표는 HlodBuildInterface 모듈이 먼저 올렸다.
        sources_ = context.Services().Find<HlodSourceTable>();
        builders_ = context.Services().Find<HlodBuilderTable>();
        if (shell == nullptr || sources_ == nullptr || builders_ == nullptr) {
            Log::Error(LogHlodEditor,
                       "The command {Command} needs the editor shell and the HLOD builder tables",
                       BakeHlodCommandName);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        modules_ = &context.Loader();
        const auto bake = [this](editor::ShellCommandletContext& commandlet,
                                 Span<const StringView> args) noexcept {
            return Bake(commandlet, args);
        };
        auto token = shell->Extensions().RegisterCommandlet(
            {.name = BakeHlodCommandName,
             .run = editor::CommandletExtension::Run::CreateLambda(bake),
             .stopsOnRequest = true,
             .lease = context.Lease()});
        if (!token) {
            Log::Error(LogHlodEditor, "The command {Command} could not be registered: {Error}",
                       BakeHlodCommandName, ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        token_ = Move(token.Value());
        return RegisterLayerCheck(shell->Extensions(), context.Lease());
    }

    void Shutdown() noexcept override {
        layerCheck_.Reset();
        token_.Reset();
        modules_ = nullptr;
        builders_ = nullptr;
        sources_ = nullptr;
    }

private:
    Result<void> RegisterLayerCheck(editor::ShellExtensions& extensions,
                                    const ModuleLease& lease) noexcept {
        auto hook = extensions.RegisterAssetPreSave(
            {.type = GeneratedType<HlodLayerAsset>::Id(),
             .hook = editor::AssetPreSaveHook::CreateLambda(
                 [](const editor::AssetPreSaveArgs& args) noexcept {
                     return CheckHlodLayerBeforeSave(args.packages, args.asset);
                 }),
             .lease = lease});
        if (!hook) {
            Log::Error(LogHlodEditor,
                       "The save check of HLOD layers could not be registered: {Error}",
                       ErrorCodeName(hook.Error()));
            return Result<void>::Failure(hook.Error());
        }

        layerCheck_ = Move(hook.Value());
        return Result<void>::Success();
    }

    Result<int32> Bake(editor::ShellCommandletContext& commandlet,
                       Span<const StringView> args) noexcept {
        const auto readProfile = [this, &commandlet](editor::EditorAssetSession& assets,
                                                     TargetProfile& profile) noexcept {
            editor::ShellHostProfile host(commandlet.allocator, *modules_, assets.Types(), assets);
            return host.ReadProfile(profile);
        };
        const BakeHlodInputs inputs{*sources_, *builders_,
                                    BakeHlodInputs::ReadProfile::CreateLambda(readProfile)};
        return RunBakeHlodCommand(inputs, commandlet, args);
    }

    const HlodSourceTable* sources_ = nullptr;
    const HlodBuilderTable* builders_ = nullptr;
    ModuleLoader* modules_ = nullptr;
    editor::ShellExtensionToken token_;
    editor::ShellExtensionToken layerCheck_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::HlodEditorModule, HlodEditor)
