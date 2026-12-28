#include "TerrainShellSceneDriver.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFramework/Rendering/ShellSceneContent.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Engine/PendingWorkRegistry.h>

namespace rocks {

TerrainShellSceneDriver::TerrainShellSceneDriver(const editor::ShellExtensions& extensions,
                                                 const PendingWorkRegistry* work) noexcept
    : extensions_(extensions), work_(work) {
}

bool TerrainShellSceneDriver::CanRender() const noexcept {
    const editor::ShellSceneRendering* scenes = extensions_.Scenes();
    return scenes != nullptr && scenes->CanRender();
}

uint64 TerrainShellSceneDriver::LoadingCount() const noexcept {
    const editor::ShellSceneRendering* scenes = extensions_.Scenes();
    const uint64 count = scenes != nullptr ? scenes->PendingContentCount() : 0;
    // 뒤에서 하는 일은 장면이 무엇을 기다릴 때만 센다. 장면과 상관없는 일일 수 있다.
    return count != 0 && work_ != nullptr ? count + work_->RemainingCount() : count;
}

bool TerrainShellSceneDriver::IsContentCurrent() const noexcept {
    const editor::ShellSceneRendering* scenes = extensions_.Scenes();
    return scenes != nullptr && scenes->Content() == editor::ShellSceneContent::Current;
}

void TerrainShellSceneDriver::Advance() noexcept {
    if (editor::ShellSceneRendering* scenes = extensions_.Scenes()) {
        scenes->Advance();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
