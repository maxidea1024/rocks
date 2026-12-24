#include <Core/ScopeExit.h>
#include <UiWorld/WorldWidgetPresenter.h>

namespace rocks::ui {

namespace {

// 보관 표면은 투명 바탕에 그린다(합성 셰이더가 미리 곱한 알파로 읽는다).
constexpr LinearColor WorldWidgetClear{0, 0, 0, 0};

} // namespace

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

    if (!redraw_ && root_.Lock().Get() == root.Get() && size_ == size &&
        revision_ == cache.Value()->Revision() && !prepared.Value() &&
        buffer.PendingPassCount() == pendingBefore) {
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

    if (auto added = buffer.AddRetainedPass(surface_, width, height, WorldWidgetClear, batch_);
        !added) {
        children_.InvalidateCaptures();
        return Result<bool>::Failure(added.Error());
    }

    root_ = root;
    size_ = size;
    revision_ = cache.Value()->Revision();
    redraw_ = false;
    statistics_.PublishFrame(component.WindowApplication(), &children_, batch_);
    published = true;
    return Result<bool>::Success(true);
}

void WorldWidgetPresenter::SkipFrame() noexcept {
    statistics_.PublishIdle();
}

Result<WorldWidgetClipPlane>
WorldWidgetPresenter::Project(const WorldWidgetComponent& component,
                              const Mat4d& viewProjection) const noexcept {
    const auto root = component.WindowRoot();
    if (!component.IsWidgetActive() || component.IsScreenSpace() || !root || surface_.IsNull() ||
        root_.Lock().Get() != root.Get() || size_ != component.CurrentDrawSize()) {
        return Result<WorldWidgetClipPlane>::Failure(ErrorCode::NotReady);
    }

    Vec3d tl, tr, bl;
    component.PlaneCorners(tl, tr, bl);
    return WorldWidgetClipPlane::Project(tl, tr, bl, viewProjection);
}

} // namespace rocks::ui
