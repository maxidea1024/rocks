// 셸 장면의 render target(Docs/Design/Terrain 17.7절).
#include "TerrainShellTargetStore.h"

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Graphics/DeviceTypes.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

TextureRenderCache* TerrainShellTargetStore::Textures() const noexcept {
    const editor::ShellSceneRendering* scenes = extensions_.Scenes();
    TextureRenderCache* textures = scenes != nullptr ? scenes->Textures() : nullptr;
    return textures != nullptr && !textures->IsShutDown() ? textures : nullptr;
}

bool TerrainShellTargetStore::IsAttached() const noexcept {
    return extensions_.Services() != nullptr;
}

bool TerrainShellTargetStore::IsReady() const noexcept {
    return Textures() != nullptr;
}

Result<void> TerrainShellTargetStore::Acquire(const AssetId& target) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->Acquire(target)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

void TerrainShellTargetStore::Release(const AssetId& target) noexcept {
    TextureRenderCache* textures = Textures();
    if (textures == nullptr) {
        // 캐시가 끝나면서 모두 놓았다.
        return;
    }

    if (auto released = textures->Release(target); !released) {
        Log::Warning(LogTerrainEditor, "A render target could not be released: {Error}",
                     ErrorCodeName(released.Error()));
    }
}

Result<RenderTargetWriteTarget> TerrainShellTargetStore::Describe(const AssetId& target) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->WriteTarget(target)
                               : Result<RenderTargetWriteTarget>::Failure(ErrorCode::NotReady);
}

Result<void> TerrainShellTargetStore::Clear(const AssetId& target,
                                            const LinearColor& color) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->ClearRenderTarget(target, color)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

Result<void> TerrainShellTargetStore::Upload(const AssetId& target, const TerrainFileSize& size,
                                             usize rowBytes, Span<const uint8> bytes) noexcept {
    TextureRenderCache* textures = Textures();
    if (textures == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const graphics::TextureRegion2D region{.x = 0,
                                           .y = 0,
                                           .width = static_cast<uint32>(size.width),
                                           .height = static_cast<uint32>(size.height)};
    return textures->UploadRenderTarget(target, 0, region, rowBytes, bytes);
}

Result<void> TerrainShellTargetStore::Finish(const AssetId& target) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->FinishRenderTargetWrite(target)
                               : Result<void>::Failure(ErrorCode::NotReady);
}

Result<uint64> TerrainShellTargetStore::Read(const AssetId& target) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->ReadRenderTarget(target)
                               : Result<uint64>::Failure(ErrorCode::NotReady);
}

Result<RenderTargetRead> TerrainShellTargetStore::Take(uint64 number) noexcept {
    TextureRenderCache* textures = Textures();
    return textures != nullptr ? textures->TakeRenderTargetRead(number)
                               : Result<RenderTargetRead>::Failure(ErrorCode::NotReady);
}

void TerrainShellTargetStore::Cancel(uint64 number) noexcept {
    if (TextureRenderCache* textures = Textures()) {
        textures->CancelRenderTargetRead(number);
    }
}

} // namespace rocks
