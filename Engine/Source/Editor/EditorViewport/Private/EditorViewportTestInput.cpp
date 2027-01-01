#include <EditorViewport/EditorViewportTestInput.h>

#include <Base/InitializerList.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Input/InputTypes.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace {

// 이동 축의 화살표가 원점에서 떨어진 거리(gizmo 단위)다.
constexpr double GizmoArrowUnits = 79.0;

} // namespace

bool SendEditorViewportPointer(const EditorViewportView& view, ui::PointerEventType type,
                               const Vec2d& pixel) noexcept {
    ui::Application* const app = ui::Application::Find(view);
    const auto bounds = view.GetGeometry().WindowBounds();
    const IntVec2 pixels = view.PixelSize();
    if (app == nullptr || !bounds || pixels.x <= 0 || pixels.y <= 0) {
        return false;
    }

    const Vec2 size = bounds.Value().max - bounds.Value().min;
    const Vec2 at = bounds.Value().min + Vec2(static_cast<float>(pixel.x / pixels.x) * size.x,
                                              static_cast<float>(pixel.y / pixels.y) * size.y);
    return app->RoutePointer({.type = type, .position = at, .button = input::MouseButton::Left})
        .IsOk();
}

Optional<EditorViewportGizmoGrab> FindGizmoMoveGrab(const EditorViewportView& view,
                                                    const EditorViewportGizmoFrame& frame,
                                                    double distance) noexcept {
    const IntVec2 size = view.PixelSize();
    const auto projection = EditorViewportProjection::Make(view.Navigation().Camera(), size);
    const Optional<Vec2d> center =
        projection ? projection->WorldToPixel(frame.origin) : Optional<Vec2d>();
    if (!center) {
        return {};
    }

    const double arrow = GizmoArrowUnits * EditorViewportGizmoSizeCoefficient *
                         static_cast<double>(view.DpiScale()) *
                         projection->WorldPerPixel(frame.origin);
    const auto inside = [&size](const Vec2d& pixel) noexcept {
        return pixel.x > 0.0 && pixel.y > 0.0 && pixel.x < size.x && pixel.y < size.y;
    };
    Optional<EditorViewportGizmoGrab> found;
    double longest = 0.0;
    for (const Vec3d& axis : {frame.axisX, frame.axisY, frame.axisZ}) {
        const Vec2d tip = projection->WorldToPixel(frame.origin + axis * arrow).ValueOr(*center);
        const double length = (tip - *center).Length();
        if (length <= longest) {
            continue;
        }

        const Vec2d end = tip + (tip - *center) * (distance / length);
        if (inside(tip) && inside(end)) {
            longest = length;
            found = EditorViewportGizmoGrab{.from = tip, .to = end};
        }
    }

    return found;
}

} // namespace rocks::editor
