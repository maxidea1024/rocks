#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Input/InputTypes.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/ViewDesc.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>

// 애니메이션 미리 보기를 눌러 고르는 시험이 함께 쓴다(Docs/Design/AnimationGraph 23.8.2절,
// Docs/Design/IkRig 6.9절). bench는 PreviewWindowBench다.
namespace rocks::editor::animation_preview_pick_test_support {

// World 자리의 출력 픽셀이다.
inline Vec2d PixelInView(const EditorViewportView& view, const Vec3d& point) noexcept {
    const auto projection =
        EditorViewportProjection::Make(view.Navigation().Camera(), view.PixelSize());
    CHECK(projection.HasValue());
    return projection.HasValue() ? projection.Value().WorldToPixel(point).ValueOr(Vec2d())
                                 : Vec2d();
}

inline Vec2 CenterOfElement(const ui::Element& element) noexcept {
    const ui::Geometry& geometry = element.GetGeometry();
    return geometry.render.Apply(geometry.size * 0.5f);
}

// held를 누른 채 viewport의 가운데를 누른다. 답은 AnswerPreviewPick이 준다.
template <class Bench>
bool ClickPreview(Bench& bench, input::Key held = input::Key::None) noexcept {
    const bool isHeld = held == input::Key::None || bench.screen.Key(held);
    const bool isClicked = isHeld && bench.screen.Click(CenterOfElement(bench.View()));
    return isClicked && (held == input::Key::None || bench.screen.Key(held, false));
}

// 기다리는 클릭에 답한다: 누른 칸이 element다. 기다리는 것이 없으면 거짓이다.
template <class Bench>
bool AnswerPreviewPick(Bench& bench, uint32 element) noexcept {
    EditorPreviewViewport& viewport = bench.Viewport();
    Array<render::EditorPickRequest> requests(bench.screen.allocator);
    if (!viewport.CollectEditorPicks(render::ViewDesc{}, requests) || requests.Size() != 1u) {
        return false;
    }

    viewport.OnSceneViewDrawn();
    render::EditorPickResult result(bench.screen.allocator);
    result.request = requests[0].request;
    result.origin = requests[0].point;
    result.size = IntVec2(1, 1);
    if (!result.instances.TryPushBack(render::RenderInstanceId{}) ||
        !result.elements.TryPushBack(element)) {
        return false;
    }

    viewport.OnEditorPickResult(result);
    return true;
}

} // namespace rocks::editor::animation_preview_pick_test_support
