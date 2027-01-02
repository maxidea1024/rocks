#include <EditorViewport/EditorViewportAxisIndicator.h>

#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <UiCore/Brush.h>
#include <UiCore/LineStyle.h>
#include <UiCore/VectorImageKey.h>

// 편집 viewport 축 표시다(Docs/Design/RocksStrata 37.14절 6).
namespace rocks::editor {

namespace {

// 축 색(선형 — UE AxisDisplayInfo::GetAxisColor)이다.
constexpr LinearColor AxisIndicatorColors[3] = {
    {0.594f, 0.0197f, 0.0f, 1.0f}, {0.1349f, 0.3959f, 0.0f, 1.0f}, {0.0251f, 0.207f, 0.85f, 1.0f}};
// 그림자 밝기 배율(UE HSV V × 0.2 — 색 전체 × 0.2와 같다)이다.
constexpr float AxisIndicatorShadowScale = 0.2f;
// 축 선 두께(논리 단위 — UE FEditorViewportClient::DrawAxes)다.
constexpr float AxisIndicatorLineThickness = 1.0f;
// 글자 칸 한 변(논리 단위)과 글자 그림자 어긋남이다.
constexpr float AxisIndicatorLabelSize = 10.0f;
constexpr Vec2 AxisIndicatorLabelShadowOffset{1.0f, 1.0f};
// 원점 칸(바깥 4×4 어두운·안 2×2 회색 — UE OutsideTileItem·InsideTileItem)이다.
constexpr float AxisIndicatorOuterTile = 4.0f;
constexpr float AxisIndicatorInnerTile = 2.0f;
constexpr LinearColor AxisIndicatorOuterColor{0.05f, 0.05f, 0.05f, 1.0f};
constexpr LinearColor AxisIndicatorInnerColor{0.2f, 0.2f, 0.2f, 1.0f};
// 이보다 짧은 화면 축(px)은 그리지 않는다.
constexpr float AxisIndicatorMinScreenLength = 1.0f;

constexpr ui::VectorImageKey AxisIndicatorLabels[3] = {
    ui::VectorImageKey::FromPath("Viewport/AxisX"), ui::VectorImageKey::FromPath("Viewport/AxisY"),
    ui::VectorImageKey::FromPath("Viewport/AxisZ")};

LinearColor AxisShadowOf(const LinearColor& color) noexcept {
    return {color.r * AxisIndicatorShadowScale, color.g * AxisIndicatorShadowScale,
            color.b * AxisIndicatorShadowScale, color.a};
}

ui::Geometry AxisChildRect(const ui::Geometry& parent, Vec2 position, Vec2 size) noexcept {
    ui::AffineTransform2D layout;
    layout.tx = position.x;
    layout.ty = position.y;
    return parent.MakeChild(size, layout, ui::AffineTransform2D{}, Vec2{});
}

Result<void> AxisLine(ui::PaintList& list, const ui::Geometry& geometry, Vec2 from, Vec2 to,
                      const LinearColor& color, int32 layer) noexcept {
    const Vec2 points[2] = {from, to};
    ui::LineStyle style;
    style.color = color;
    style.thickness = AxisIndicatorLineThickness;
    return list.TryAddLines(geometry, Span<const Vec2>(points, 2), style, layer);
}

Result<void> AxisLabel(ui::PaintList& list, const ui::Geometry& geometry, Vec2 center,
                       ui::VectorImageKey label, const LinearColor& color, int32 layer) noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    brush.vectorImage = label;
    brush.imageSize = {AxisIndicatorLabelSize, AxisIndicatorLabelSize};
    const Vec2 size{AxisIndicatorLabelSize, AxisIndicatorLabelSize};
    const Vec2 corner = center - size * 0.5f;
    // 픽셀에 맞춘다(SVG 래스터가 흐리지 않게).
    const Vec2 snapped{math::Round(corner.x), math::Round(corner.y)};
    return list.TryAddBrush(AxisChildRect(geometry, snapped, size), brush, color, layer);
}

} // namespace

void EditorViewportAxisScreenVectors(const Rotator<double>& rotation, Vec2 (&out)[3]) noexcept {
    const EditorViewportAxes axes = EditorViewportAxesOf(rotation);
    // 세계 축 e의 view 오른쪽 성분은 right의 그 축 성분이다(정규 직교 기저).
    const double rights[3] = {axes.right.x, axes.right.y, axes.right.z};
    const double ups[3] = {axes.up.x, axes.up.y, axes.up.z};
    for (uint32 axis = 0; axis < 3; ++axis) {
        out[axis] = Vec2{static_cast<float>(rights[axis]), static_cast<float>(-ups[axis])};
    }
}

Result<void> PaintEditorViewportAxisIndicator(ui::PaintList& list, const ui::Geometry& geometry,
                                              const Rotator<double>& rotation,
                                              int32 layer) noexcept {
    if (geometry.size.x < EditorViewportAxisMinElementSize ||
        geometry.size.y < EditorViewportAxisMinElementSize) {
        return Result<void>::Success();
    }

    Vec2 screen[3];
    EditorViewportAxisScreenVectors(rotation, screen);
    const Vec2 origin{EditorViewportAxisOriginInset,
                      geometry.size.y - EditorViewportAxisOriginInset};
    for (uint32 axis = 0; axis < 3; ++axis) {
        const Vec2 tip = origin + screen[axis] * EditorViewportAxisLength;
        const Vec2 delta = tip - origin;
        if (math::Sqrt(delta.x * delta.x + delta.y * delta.y) < AxisIndicatorMinScreenLength) {
            continue;
        }

        // 그림자는 긴 쪽에 수직으로 1 어긋난다(UE GetShadowOffset).
        const Vec2 shadowOffset =
            math::Abs(delta.x) > math::Abs(delta.y) ? Vec2{0.0f, 1.0f} : Vec2{1.0f, 0.0f};
        const LinearColor color = AxisIndicatorColors[axis];
        const LinearColor shadow = AxisShadowOf(color);
        if (auto drawn =
                AxisLine(list, geometry, origin + shadowOffset, tip + shadowOffset, shadow, layer);
            !drawn) {
            return drawn;
        }

        if (auto drawn = AxisLine(list, geometry, origin, tip, color, layer); !drawn) {
            return drawn;
        }

        const Vec2 labelCenter =
            origin + screen[axis] * (EditorViewportAxisLength + EditorViewportAxisLabelDistance);
        if (auto drawn = AxisLabel(list, geometry, labelCenter + AxisIndicatorLabelShadowOffset,
                                   AxisIndicatorLabels[axis], shadow, layer);
            !drawn) {
            return drawn;
        }

        if (auto drawn =
                AxisLabel(list, geometry, labelCenter, AxisIndicatorLabels[axis], color, layer);
            !drawn) {
            return drawn;
        }
    }

    const float tiles[2] = {AxisIndicatorOuterTile, AxisIndicatorInnerTile};
    const LinearColor tileColors[2] = {AxisIndicatorOuterColor, AxisIndicatorInnerColor};
    for (uint32 tile = 0; tile < 2; ++tile) {
        const float half = math::Floor(tiles[tile] * 0.5f);
        const ui::PaintBox box{
            AxisChildRect(geometry, origin - Vec2{half, half}, {tiles[tile], tiles[tile]}),
            tileColors[tile], layer};
        if (auto drawn = list.TryAddBox(box); !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
