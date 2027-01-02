#include "ScreenCanvasTargetDraw.h"

#include <Core/Move.h>
#include <Engine/Engine.h>
#include <EngineAssets/FindAssetManager.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/UiAssetBrushes.h>
#include <UiWorld/UiTargetPasses.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/World.h>

#include "ScreenCanvasTarget.h"

namespace rocks {

ScreenCanvasServices ScreenCanvasServices::Find(World& world) noexcept {
    ScreenCanvasServices found;
    found.assets = FindAssetManager(world);
    found.canDraw = ui::CanRecordUiTargetPasses(world);
    auto* const viewports = GetEngineSubsystem<GameViewportUiSubsystem>(world);
    GameViewportUi* viewport = nullptr;
    if (viewports != nullptr) {
        viewport = viewports->Viewport();
        found.shaper = viewports->TextShaper();
    }

    if (const auto* widgets = world.GetSubsystem<ui::WorldWidgetSubsystem>()) {
        // HUD가 없는 호스트는 화면을 월드 위젯에만 붙인다.
        viewport = viewport != nullptr ? viewport : widgets->Viewport();
    }

    if (viewport != nullptr) {
        found.app = &viewport->App();
    }

    return found;
}

ScreenCanvasTargetDraw::ScreenCanvasTargetDraw(Allocator& allocator, World& world,
                                               Vec2 size) noexcept
    : world_(world), labels_(allocator, ui::LabelSharing::PerFrame), materials_(allocator),
      images_(allocator), fonts_(allocator), drawing_(allocator), list_(allocator),
      batch_(allocator) {
    view_.rectSize = size;
}

ScreenCanvasTargetDraw::~ScreenCanvasTargetDraw() noexcept = default;

Result<void> ScreenCanvasTargetDraw::Paint(const ScreenCanvasServices& services, Painter painter,
                                           void* context) noexcept {
    labels_.SetTextShaper(services.shaper);
    if (auto begun = labels_.Begin(); !begun) {
        return begun;
    }

    images_.Begin(services.app != nullptr ? services.app->GetAssetResolver() : nullptr);
    fonts_.Begin(services.assets);
    if (services.app != nullptr) {
        services.app->PreparePaintList(list_);
    } else {
        list_.Clear();
    }

    ScreenCanvasTarget target{view_, list_, labels_, images_, fonts_};
    target.world = &world_;
    target.drawing = &drawing_;
    target.materials = &materials_;
    ScreenCanvas canvas(target);
    auto painted = painter(context, canvas);
    labels_.Trim();
    const ErrorCode error = canvas.FirstError();
    return error == ErrorCode::None ? Move(painted) : Result<void>::Failure(error);
}

Result<void> ScreenCanvasTargetDraw::Draw(const ScreenCanvasServices& services, Painter painter,
                                          void* context) noexcept {
    auto drawn = Paint(services, painter, context);
    drawing_.EndRecording();
    return drawn;
}

Result<void> ScreenCanvasTargetDraw::WaitForScreen() noexcept {
    return Result<void>::Failure(++screenWaits_ <= MaxScreenWaits ? ErrorCode::NotReady
                                                                  : ErrorCode::Unsupported);
}

Result<void> ScreenCanvasTargetDraw::Repaint(const ScreenCanvasServices& services) noexcept {
    if (services.app == nullptr || !services.canDraw) {
        return WaitForScreen();
    }

    drawing_.BeginReplay();
    const uint64 lostGlyphs = ui::PaintList::GlyphResolveFailures();
    auto drawn = Paint(
        services,
        [](void* context, ScreenCanvas& canvas) noexcept {
            static_cast<const ScreenCanvasDrawing*>(context)->Replay(canvas);
            return Result<void>::Success();
        },
        &drawing_);
    if (!drawn) {
        return drawn;
    }

    // 글꼴이나 에셋을 읽는 곳이 없는 화면도 있다.
    if (drawing_.MissesService()) {
        return WaitForScreen();
    }

    screenWaits_ = 0;
    if (drawing_.IsWaiting()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 그림은 한 번 그리고 남으므로, 빠진 글리프, 올리지 않은 글리프, 거리장의 자리표시로 그리지
    // 않는다.
    if (ui::PaintList::GlyphResolveFailures() != lostGlyphs ||
        (services.shaper && services.shaper->HasPendingGlyphs(list_.Boxes()))) {
        return Result<void>::Failure(++glyphWaits_ <= MaxGlyphWaits ? ErrorCode::NotReady
                                                                    : ErrorCode::DependencyFailed);
    }

    glyphWaits_ = 0;
    return Result<void>::Success();
}

bool ScreenCanvasTargetDraw::ReadsTarget(const RenderTargetRef& target) const noexcept {
    return drawing_.DrawsImage(target.IsRuntime() ? ui::UiAssetKeyOf(target.runtime)
                                                  : ui::UiAssetKey{target.asset.value});
}

void ScreenCanvasTargetDraw::Preload() noexcept {
    // 글꼴을 읽은 뒤에야 그 페이지를 읽기 시작할 수 있다. 차례가 왔을 때의 결과만 쓴다.
    if (drawing_.IsWaiting()) {
        (void)Prepare();
    }
}

Result<void> ScreenCanvasTargetDraw::Prepare() noexcept {
    return Repaint(ScreenCanvasServices::Find(world_));
}

Result<const render::RenderTargetPasses*>
ScreenCanvasTargetDraw::Record(FrameArena& arena) noexcept {
    using Recorded = Result<const render::RenderTargetPasses*>;
    if (auto built = batch_.Build(list_); !built) {
        return Recorded::Failure(built.Error());
    }

    return ui::RecordUiTargetPasses(world_, arena, batch_);
}

} // namespace rocks
