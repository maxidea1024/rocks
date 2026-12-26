// render target 주고받기와 셸(Docs/Design/Terrain 17.7절).
#include "TerrainTargetShell.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainTargetCommands.h"
#include "TerrainTargetLogOutput.h"

#include <Config/ConfigContext.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellFrameExtension.h>
#include <EditorFramework/Shell/ShellTryoutState.h>

namespace rocks {

TerrainTargetShell::TerrainTargetShell(TerrainEditorWorldService& service,
                                       editor::ShellExtensions& extensions) noexcept
    : extensions_(extensions), store_(extensions),
      transfer_(service, store_, TerrainTargetLogOutput()) {
}

TerrainTargetShell::~TerrainTargetShell() {
    // 셸이 붙어 있으면 Detach를 부른다.
    token_.Reset();
}

Result<void> TerrainTargetShell::Register(ModuleLease lease) noexcept {
    auto token = extensions_.RegisterFrameExtension(
        {.owner = "TerrainEditor",
         .update = Delegate<void()>::CreateLambda([this]() noexcept { Update(); }),
         .needsFrames =
             Delegate<bool()>::CreateLambda([this]() noexcept { return transfer_.IsBusy(); }),
         .detach = Delegate<void()>::CreateLambda([this]() noexcept { Detach(); }),
         .lease = Move(lease)});
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    token_ = Move(token.Value());
    return Result<void>::Success();
}

void TerrainTargetShell::Update() noexcept {
    const editor::PanelServices* services = extensions_.Services();
    if (services == nullptr) {
        return;
    }

    Bind(services->settings);
    transfer_.Update(
        {.levels = services->levels,
         .assets = services->assets,
         .isTryout = services->tryout != nullptr && services->tryout->IsTryoutInProgress()});
}

void TerrainTargetShell::Detach() noexcept {
    if (settings_ != nullptr) {
        UnbindTerrainTargetCommands(*settings_, transfer_);
        settings_ = nullptr;
    }

    transfer_.Detach();
}

void TerrainTargetShell::Bind(config::ConfigContext* settings) noexcept {
    if (settings == nullptr || settings == settings_) {
        return;
    }

    settings_ = settings;
    if (auto bound = BindTerrainTargetCommands(*settings, transfer_); !bound) {
        Log::Error(LogTerrainEditor,
                   "The terrain render target commands could not be bound: {Error}",
                   ErrorCodeName(bound.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
