#include <Core/ScopeExit.h>
#include <UiCore/Rendering/ContentRevision.h>
#include <UiWorld/WorldWidgetPresenter.h>

namespace rocks::ui {

WorldWidgetPresenter::WorldWidgetPresenter(Allocator& allocator, UiRenderer& renderer) noexcept
    : renderer_(renderer), children_(allocator, renderer, UiTargetBlendSpace::Linear),
      batch_(allocator) {
}

WorldWidgetPresenter::~WorldWidgetPresenter() noexcept {
    if (!surface_.IsNull()) {
        renderer_.ReleaseTexture(surface_);
    }
}

UiTextureId WorldWidgetPresenter::Resource() const noexcept {
    return surface_;
}

Result<bool> WorldWidgetPresenter::Prepare(WorldWidgetComponent& component, uint64 frame,
                                           const FrameTime& time, UiDrawBuffer& buffer) noexcept {
    bool published = false;
    ROCKS_ON_SCOPE_EXIT {
        if (!published) {
            statistics_.PublishIdle();
        }
    };
    // 그리기 프레임마다 한 번 프레임을 연다(Docs/Design/UiToolkit 20.3절).
    component.WindowApplication().BeginFrame(time, NumericLimits<double>::Max());
    // 광선 자리가 가만히 있어도 지난 프레임에 위젯이 바뀌었으면 hover를
    // 고친다(Docs/Design/UiToolkit 20.14절 — 배치 전).
    auto synthesized = component.WindowApplication().SynthesizePointerMoves();
    if (!synthesized) {
        return Result<bool>::Failure(synthesized.Error());
    }

    auto arranged = component.PrepareWindow();
    if (!arranged) {
        return Result<bool>::Failure(arranged.Error());
    }

    const auto root = component.WindowRoot();
    const Vec2 size = component.CurrentDrawSize();
    const uint32 width = static_cast<uint32>(size.x), height = static_cast<uint32>(size.y);
    if (!root) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 원하는 크기가 0인 위젯은 그릴 것이 없다(DrawAtDesiredSize).
    if (width == 0 || height == 0) {
        return Result<bool>::Success(false);
    }

    const LinearColor clear = component.SurfaceClearColor();
    const usize pendingBefore = buffer.PendingPassCount();
    if (children_.CaptureChangedContent(renderer_.HasPendingMaterialUpdates())) {
        redraw_ = true;
    }

    auto prepared = children_.Record(root, frame, width, height, buffer);
    if (!prepared) {
        return Result<bool>::Failure(prepared.Error());
    }

    // 아래에서 실패하면 호출자가 쌓인 pass를 버린다. 이번에 캡처한 표면은 다음에 다시 그린다.
    auto cache = component.WindowApplication().UpdateArrangedPaintCache();
    if (!cache) {
        children_.InvalidateCaptures();
        return Result<bool>::Failure(cache.Error());
    }

    // 위젯이 그대로여도 그리는 텍스처의 내용이 바뀌었으면 다시 그린다(render target, 장면 화면).
    const uint64 textureContent = renderer_.TextureContentRevision();
    const bool contentChanged = DrawsChangedContent(renderer_, batch_, textureContentSeen_,
                                                    renderer_.HasPendingMaterialUpdates());
    if (!redraw_ && !contentChanged && root_.Lock().Get() == root.Get() && size_ == size &&
        clear_ == clear && revision_ == cache.Value()->Revision() && !prepared.Value() &&
        buffer.PendingPassCount() == pendingBefore) {
        textureContentSeen_ = textureContent;
        statistics_.PublishFrame(component.WindowApplication(), &children_, batch_);
        published = true;
        return Result<bool>::Success(false);
    }

    if (auto updated = batch_.Update(*cache.Value()); !updated) {
        children_.InvalidateCaptures();
        return Result<bool>::Failure(updated.Error());
    }

    if (surface_.IsNull()) {
        auto made = renderer_.CreateRenderTarget(width, height, UiTextureSampling::Premultiplied,
                                                 UiTargetBlendSpace::Linear);
        if (!made) {
            children_.InvalidateCaptures();
            return Result<bool>::Failure(made.Error());
        }

        surface_ = made.Value();
    } else if (size_ != size) {
        if (auto resized = renderer_.ResizeRenderTarget(surface_, width, height); !resized) {
            children_.InvalidateCaptures();
            return Result<bool>::Failure(resized.Error());
        }
    }

    if (auto added = buffer.AddRetainedPass(surface_, width, height, clear, batch_); !added) {
        children_.InvalidateCaptures();
        return Result<bool>::Failure(added.Error());
    }

    root_ = root;
    size_ = size;
    clear_ = clear;
    revision_ = cache.Value()->Revision();
    redraw_ = false;
    textureContentSeen_ = textureContent;
    statistics_.PublishFrame(component.WindowApplication(), &children_, batch_);
    published = true;
    return Result<bool>::Success(true);
}

void WorldWidgetPresenter::Invalidate() noexcept {
    redraw_ = true;
    children_.InvalidateCaptures();
}

bool WorldWidgetPresenter::NeedsRedraw() const noexcept {
    return redraw_ || children_.HasDroppedTargets();
}

void WorldWidgetPresenter::AdvanceTextureContentSeen(uint64 beforeUpload) noexcept {
    children_.AdvanceTextureContentSeen(beforeUpload);
    if (textureContentSeen_ >= beforeUpload) {
        textureContentSeen_ = renderer_.TextureContentRevision();
    }
}

void WorldWidgetPresenter::SkipFrame() noexcept {
    children_.SkipCapture();
    statistics_.PublishIdle();
}

} // namespace rocks::ui
