// 스크립트 brush를 그리는 GPU 접점(Docs/Design/Terrain 18.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainSceneBrushRenderer.h"

#include <Core/Move.h>
#include <Graphics/DeviceTypes.h>
#include <Texture/RenderTargetTexture.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/RenderTargetScene.h>
#include <WorldIntegration/Textures/RenderTargetReads.h>

namespace rocks {

RenderSceneSubsystem* TerrainSceneBrushRenderer::Scene() const noexcept {
    return world_.GetSubsystem<RenderSceneSubsystem>();
}

bool TerrainSceneBrushRenderer::IsReady() const noexcept {
    const RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr && scene->Connection() != nullptr;
}

uint64 TerrainSceneBrushRenderer::ConnectionSerial() const noexcept {
    const RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->ConnectionSerial() : 0;
}

Result<RenderTargetRef> TerrainSceneBrushRenderer::Create(TerrainBrushTarget kind, int32 sizeX,
                                                          int32 sizeY) noexcept {
    using TargetResult = Result<RenderTargetRef>;
    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        return TargetResult::Failure(ErrorCode::Unsupported);
    }

    if (sizeX <= 0 || sizeY <= 0) {
        return TargetResult::Failure(ErrorCode::InvalidArgument);
    }

    RenderTargetTextureDesc desc;
    desc.sizeX = static_cast<uint32>(sizeX);
    desc.sizeY = static_cast<uint32>(sizeY);
    desc.format = kind == TerrainBrushTarget::Height ? RenderTargetTextureFormat::R32Float
                                                     : RenderTargetTextureFormat::R8;
    // brush가 texel 하나를 읽으므로 가장자리 밖은 가장자리의 값이다.
    desc.sampler.addressU = TextureAddress::Clamp;
    desc.sampler.addressV = TextureAddress::Clamp;
    auto made = scene->RenderTargets().Create(desc);
    return made ? TargetResult::Success(RenderTargetRef(made.Value()))
                : TargetResult::Failure(made.Error());
}

void TerrainSceneBrushRenderer::Release(const RenderTargetRef& target) noexcept {
    if (RenderSceneSubsystem* const scene = Scene()) {
        // 스크립트의 필드와 머티리얼의 값이 사용자로 남을 수 있으므로 메모리부터 놓는다. 줄이지
        // 못해도 사용자가 모두 빠지면 사라진다.
        if (auto shape = scene->RenderTargets().FindShape(target)) {
            RenderTargetShape small = shape.Value();
            small.sizeX = 1;
            small.sizeY = 1;
            (void)scene->RenderTargets().Reshape(target, small);
        }

        (void)scene->RenderTargets().Release(target);
    }
}

Result<uint64> TerrainSceneBrushRenderer::BeginGroup() noexcept {
    RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->RenderTargets().BeginGroup()
                            : Result<uint64>::Failure(ErrorCode::Unsupported);
}

ErrorCode TerrainSceneBrushRenderer::GroupError() const noexcept {
    const RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->RenderTargets().GroupError() : ErrorCode::Unsupported;
}

Result<void> TerrainSceneBrushRenderer::EndGroup(TerrainBrushDrawDone&& done) noexcept {
    RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->RenderTargets().EndGroup(Move(done))
                            : Result<void>::Failure(ErrorCode::Unsupported);
}

void TerrainSceneBrushRenderer::CancelGroup(uint64 group) noexcept {
    if (RenderSceneSubsystem* const scene = Scene()) {
        scene->RenderTargets().CancelGroup(group);
    }
}

Result<void> TerrainSceneBrushRenderer::Upload(const RenderTargetRef& target, int32 sizeX,
                                               int32 sizeY, render::RenderBlob&& pixels) noexcept {
    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const graphics::TextureRegion2D region{.width = static_cast<uint32>(sizeX),
                                           .height = static_cast<uint32>(sizeY)};
    const uint64 rowPitch = pixels.Size() / static_cast<usize>(sizeY);
    return scene->RenderTargets().Upload(target, 0, region, rowPitch, Move(pixels));
}

Result<void> TerrainSceneBrushRenderer::Copy(const RenderTargetRef& destination,
                                             const RenderTargetRef& source) noexcept {
    RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->RenderTargets().Copy(destination, source)
                            : Result<void>::Failure(ErrorCode::Unsupported);
}

void TerrainSceneBrushRenderer::Protect(const RenderTargetRef& target) noexcept {
    if (RenderSceneSubsystem* const scene = Scene()) {
        scene->RenderTargets().ProtectInGroup(target);
    }
}

Result<uint64> TerrainSceneBrushRenderer::Read(const RenderTargetRef& target) noexcept {
    RenderSceneSubsystem* const scene = Scene();
    return scene != nullptr ? scene->RenderTargets().Read(target)
                            : Result<uint64>::Failure(ErrorCode::Unsupported);
}

Result<render::RenderBlob> TerrainSceneBrushRenderer::TakeRead(uint64 read) noexcept {
    using BlobResult = Result<render::RenderBlob>;
    RenderSceneSubsystem* const scene = Scene();
    if (scene == nullptr) {
        return BlobResult::Failure(ErrorCode::Unsupported);
    }

    auto taken = scene->RenderTargets().TakeRead(read);
    return taken ? BlobResult::Success(Move(taken.Value().pixels))
                 : BlobResult::Failure(taken.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
