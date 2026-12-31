#include "AgentScenePainter.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <RasterCodec/RasterDecode.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

namespace {

constexpr usize Channels = 4;
constexpr uint32 Opaque = 255;

} // namespace

AgentScenePainter::AgentScenePainter(Allocator& allocator, ShellExtensions& extensions) noexcept
    : allocator_(allocator), extensions_(extensions) {
}

AgentScenePainter::~AgentScenePainter() noexcept {
    Stop();
}

void AgentScenePainter::SetShell(ShellSceneRendering* scenes, ui::UiRenderer* renderer,
                                 const ShellTryoutState* tryout) noexcept {
    if (scenes != scenes_) {
        Stop();
    }

    scenes_ = scenes;
    renderer_ = renderer;
    tryout_ = tryout;
}

Optional<SceneViewCamera> AgentScenePainter::UserCamera() const noexcept {
    return extensions_.ActiveViewportShownCamera();
}

Result<SceneViewCamera> AgentScenePainter::ReadShown(raster::RasterImage& out) noexcept {
    using Shown = Result<SceneViewCamera>;
    if (scenes_ == nullptr) {
        return Shown::Failure(ErrorCode::NotReady);
    }

    if (const Optional<TryoutShownView> game =
            tryout_ != nullptr ? tryout_->ShownView() : Optional<TryoutShownView>();
        game.HasValue()) {
        Result<void> read = ReadTarget(game.Value().scene, out);
        if (read && !game.Value().ui.IsNull()) {
            read = Overlay(game.Value().ui, out);
        }

        return read ? Shown::Success(game.Value().camera) : Shown::Failure(read.Error());
    }

    // 조종을 놓은 게임도 레벨 viewport에 보인다.
    const ui::UiTextureId target = extensions_.ActiveViewportTarget();
    const Optional<SceneViewCamera> camera = extensions_.ActiveViewportShownCamera();
    if (target == ui::NoUiTexture || !camera.HasValue()) {
        return Shown::Failure(ErrorCode::NotReady);
    }

    const Result<void> read = ReadTarget(target, out);
    return read ? Shown::Success(camera.Value()) : Shown::Failure(read.Error());
}

Result<void> AgentScenePainter::ReadTarget(ui::UiTextureId target,
                                           raster::RasterImage& out) noexcept {
    const IntVec2 size = scenes_->RenderTargetSize(target);
    if (size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto captured = scenes_->CaptureRenderTarget(target, out.pixels); !captured) {
        return captured;
    }

    out.format = raster::PixelFormat::RGBA8;
    out.width = static_cast<uint32>(size.x);
    out.height = static_cast<uint32>(size.y);
    if (out.pixels.Size() != usize{out.width} * out.height * Channels) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 장면 타깃의 알파는 뜻이 없다.
    for (usize alpha = Channels - 1; alpha < out.pixels.Size(); alpha += Channels) {
        out.pixels[alpha] = static_cast<uint8>(Opaque);
    }

    return Result<void>::Success();
}

Result<void> AgentScenePainter::Overlay(ui::UiTextureId target,
                                        raster::RasterImage& image) noexcept {
    if (renderer_ == nullptr) {
        return Result<void>::Success();
    }

    const auto described = renderer_->DescribeTexture(target);
    // 크기를 바꾸는 프레임에는 UI가 아직 옛 크기일 수 있다.
    if (!described || described.Value().width != image.width ||
        described.Value().height != image.height) {
        return Result<void>::Success();
    }

    Array<uint8> over(allocator_);
    const auto capture = renderer_->RequestCapture(target);
    Result<void> read =
        capture ? renderer_->WaitCapture(capture.Value()) : Result<void>::Failure(capture.Error());
    if (read) {
        read = renderer_->TakeCapture(capture.Value(), over);
    }

    if (!read) {
        return read;
    }

    if (over.Size() != image.pixels.Size()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // UI 타깃은 sRGB 값에 알파를 미리 곱한 것이고, 셸도 그 값 그대로 섞는다.
    for (usize pixel = 0; pixel + Channels <= over.Size(); pixel += Channels) {
        const uint32 behind = Opaque - over[pixel + Channels - 1];
        for (usize channel = 0; channel + 1 < Channels; ++channel) {
            const uint32 mixed = over[pixel + channel] +
                                 (image.pixels[pixel + channel] * behind + Opaque / 2) / Opaque;
            image.pixels[pixel + channel] = static_cast<uint8>(mixed < Opaque ? mixed : Opaque);
        }
    }

    return Result<void>::Success();
}

Result<void> AgentScenePainter::Start(World& world, const EditorViewportCamera& camera,
                                      IntVec2 size) noexcept {
    Stop();
    if (scenes_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (size.x <= 0 || size.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto target =
        scenes_->CreateRenderTarget(static_cast<uint32>(size.x), static_cast<uint32>(size.y));
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    target_ = target.Value();
    auto view = UniquePtr<ThumbnailSceneView>::TryMake(allocator_, *scenes_);
    if (!view) {
        Stop();
        return Result<void>::Failure(view.Error());
    }

    view_ = Move(view.Value());
    Result<void> started = view_->Start(world, camera, target_);
    if (!started) {
        Stop();
    }

    return started;
}

AgentViewProgress AgentScenePainter::Progress() const noexcept {
    if (!view_ || !view_->HasFrame()) {
        return AgentViewProgress::Nothing;
    }

    return view_->IsDrawn() ? AgentViewProgress::Ready : AgentViewProgress::Partial;
}

Result<void> AgentScenePainter::Read(raster::RasterImage& out) noexcept {
    return Progress() == AgentViewProgress::Nothing ? Result<void>::Failure(ErrorCode::NotReady)
                                                    : ReadTarget(target_, out);
}

void AgentScenePainter::Stop() noexcept {
    view_.Reset();
    if (scenes_ != nullptr && target_ != ui::NoUiTexture) {
        scenes_->ReleaseRenderTarget(target_);
    }

    target_ = ui::NoUiTexture;
}

} // namespace rocks::editor
