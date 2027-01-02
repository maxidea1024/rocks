#include <Engine/Engine.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/UiTargetPasses.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/World.h>

namespace rocks::ui {

namespace UiTargetPasses_cpp {

namespace {

LaneUiRenderer* FindRenderer(World& world) noexcept {
    const GameViewportUi* viewport = nullptr;
    if (const auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(world)) {
        viewport = viewports->Viewport();
    }

    if (const auto* widgets = world.GetSubsystem<WorldWidgetSubsystem>()) {
        if (widgets->LaneRenderer() != nullptr) {
            return widgets->LaneRenderer();
        }

        viewport = viewport != nullptr ? viewport : widgets->Viewport();
    }

    // 월드 위젯에 렌더러를 붙이지 않는 호스트(Tryout)도 화면에는 붙인다.
    return viewport != nullptr ? viewport->LaneRenderer() : nullptr;
}

} // namespace

} // namespace UiTargetPasses_cpp

bool CanRecordUiTargetPasses(World& world) noexcept {
    return UiTargetPasses_cpp::FindRenderer(world) != nullptr;
}

Result<const render::RenderTargetPasses*> RecordUiTargetPasses(World& world, FrameArena& arena,
                                                               const DrawBatch& batch) noexcept {
    LaneUiRenderer* const renderer = UiTargetPasses_cpp::FindRenderer(world);
    return renderer != nullptr
               ? renderer->RecordTargetPasses(arena, batch)
               : Result<const render::RenderTargetPasses*>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::ui
