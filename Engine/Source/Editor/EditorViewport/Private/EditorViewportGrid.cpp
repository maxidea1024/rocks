#include <EditorViewport/EditorViewportGrid.h>

#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>

// 편집 viewport 바닥 격자다(Docs/Design/RocksStrata 37.14절 3).
namespace rocks::editor {

namespace {

// 원근 가장 가는 간격의 시작(1 m)과 한 단계 올리는 높이 배율(간격 × 100 — 1 m 간격은 높이
// 100 m부터 10 m가 된다)이다.
constexpr double GridBaseSpacing = 100.0;
constexpr double GridHeightPerSpacing = 100.0;
// 간격 상한이다(유한하지만 아주 큰 높이에서 반복을 멈춘다 — 10⁷ km).
constexpr double GridMaxSpacing = 1.0e12;
// 굵은 단계는 가는 단계의 10배다.
constexpr double GridTierScale = 10.0;
constexpr int64 GridTierLines = 10;
// 흐려짐이 시작되는 거리 비율(반경의 30%까지 단계 알파 그대로)과 그 뒤 구간 비율이다.
constexpr double GridFadeSpan = 0.7;
// 원근 단계 알파(가는·굵은·가장 굵은)다.
constexpr float GridTierAlpha[EditorViewportGridTiers] = {0.22f, 0.35f, 0.5f};
// 격자 선 색(sRGB 회색)이다.
constexpr uint8 GridGray = 128;
// 직교 가는·굵은 선 알파다.
constexpr float OrthoMinorAlpha = 0.25f;
constexpr float OrthoMajorAlpha = 0.45f;
// 알파 바이트가 이보다 작으면 조각을 내지 않는다.
constexpr uint32 GridMinAlphaByte = 1;
// 직교 방향마다 선 수 상한 여유(화면 픽셀 ÷ 최소 픽셀 + 이 값)다.
constexpr int64 OrthoExtraLines = 3;

// 축 색(sRGB — UE AxisDisplayInfo 선형 색을 부호화)이다. 원근은 UE GetAxisColors 약화((색 + 0.2) ×
// 0.3, 선형)를 거친 값이다.
struct GridAxisColor {
    uint8 r;
    uint8 g;
    uint8 b;
};

constexpr GridAxisColor GridAxisFull[3] = {{203, 38, 0}, {103, 169, 0}, {44, 126, 237}};
constexpr GridAxisColor GridAxisDim[3] = {{134, 73, 69}, {89, 117, 69}, {73, 98, 152}};

uint32 GridAlphaByte(float alpha) noexcept {
    return static_cast<uint32>(math::Clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
}

uint32 GridColor(GridAxisColor color, uint32 alphaByte) noexcept {
    return render::RenderSimpleColor(color.r, color.g, color.b, static_cast<uint8>(alphaByte));
}

// 거리 d의 흐려짐 배율이다(반경 radius 안 30%는 1, 끝에서 0).
float GridFade(double distance, double radius) noexcept {
    const double fade = (radius - distance) / (GridFadeSpan * radius);
    return static_cast<float>(math::Clamp(fade, 0.0, 1.0));
}

// start → end 선을 조각으로 나눠 조각 가운데와 eye(XY) 거리로 흐린 알파를 매겨 더한다.
Result<void> AddFadedLine(const Vec3d& start, const Vec3d& end, const Vec3d& eye, double radius,
                          GridAxisColor color, float alpha, SceneViewElements& out) noexcept {
    const Vec3d step = (end - start) / static_cast<double>(EditorViewportGridSegments);
    for (uint32 segment = 0; segment < EditorViewportGridSegments; ++segment) {
        const Vec3d a = start + step * static_cast<double>(segment);
        const Vec3d b = a + step;
        const Vec3d middle = (a + b) * 0.5;
        const double dx = middle.x - eye.x;
        const double dy = middle.y - eye.y;
        const uint32 alphaByte =
            GridAlphaByte(alpha * GridFade(math::Sqrt(dx * dx + dy * dy), radius));
        if (alphaByte < GridMinAlphaByte) {
            continue;
        }

        if (auto added = out.AddLine(render::RenderDepthGroup::World,
                                     {a, b, GridColor(color, alphaByte), 0.0f});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendPerspectiveGrid(const EditorViewportCamera& camera,
                                   SceneViewElements& out) noexcept {
    const Vec3d eye = camera.perspective.location;
    const double baseSpacing = EditorViewportPerspectiveGridSpacing(math::Abs(eye.z));
    const GridAxisColor gray{GridGray, GridGray, GridGray};
    const usize tierLines = static_cast<usize>(EditorViewportGridHalfLines * 2 + 1) * 2 *
                            EditorViewportGridSegments * EditorViewportGridTiers;
    if (auto reserved = out.Reserve(render::RenderDepthGroup::World, tierLines); !reserved) {
        return reserved;
    }

    double spacing = baseSpacing;
    double coarseRadius = 0.0;
    for (uint32 tier = 0; tier < EditorViewportGridTiers; ++tier, spacing *= GridTierScale) {
        const double radius = spacing * EditorViewportGridHalfLines;
        coarseRadius = radius;
        const int64 centerX = math::RoundToInt64(eye.x / spacing);
        const int64 centerY = math::RoundToInt64(eye.y / spacing);
        const bool coarsest = tier + 1 == EditorViewportGridTiers;
        for (int64 offset = -EditorViewportGridHalfLines; offset <= EditorViewportGridHalfLines;
             ++offset) {
            // x = 상수 선(Y 방향)과 y = 상수 선(X 방향)이다. 원점 선은 축선이 따로 그리고, 굵은
            // 단계와 겹치는 선은 그 단계가 그린다.
            const int64 indices[2] = {centerX + offset, centerY + offset};
            for (uint32 direction = 0; direction < 2; ++direction) {
                const int64 index = indices[direction];
                if (index == 0 || (!coarsest && index % GridTierLines == 0)) {
                    continue;
                }

                const double at = static_cast<double>(index) * spacing;
                Vec3d start;
                Vec3d end;
                if (direction == 0) {
                    const double middle = static_cast<double>(centerY) * spacing;
                    start = Vec3d(at, middle - radius, 0.0);
                    end = Vec3d(at, middle + radius, 0.0);
                } else {
                    const double middle = static_cast<double>(centerX) * spacing;
                    start = Vec3d(middle - radius, at, 0.0);
                    end = Vec3d(middle + radius, at, 0.0);
                }

                if (auto added =
                        AddFadedLine(start, end, eye, radius, gray, GridTierAlpha[tier], out);
                    !added) {
                    return added;
                }
            }
        }
    }

    // 축선 둘은 가장 굵은 단계 반경으로 흐린다(y = 0 선은 X 색, x = 0 선은 Y 색).
    const Vec3d alongX[2] = {Vec3d(eye.x - coarseRadius, 0.0, 0.0),
                             Vec3d(eye.x + coarseRadius, 0.0, 0.0)};
    const Vec3d alongY[2] = {Vec3d(0.0, eye.y - coarseRadius, 0.0),
                             Vec3d(0.0, eye.y + coarseRadius, 0.0)};
    if (auto added =
            AddFadedLine(alongX[0], alongX[1], eye, coarseRadius, GridAxisDim[0], 1.0f, out);
        !added) {
        return added;
    }

    return AddFadedLine(alongY[0], alongY[1], eye, coarseRadius, GridAxisDim[1], 1.0f, out);
}

Result<void> AppendOrthoGrid(const EditorViewportCamera& camera, IntVec2 pixelSize,
                             SceneViewElements& out) noexcept {
    const double unitsPerPixel = camera.OrthoUnitsPerPixel();
    const double spacing = EditorViewportOrthoGridSpacing(unitsPerPixel);
    const EditorViewportAxes axes = EditorViewportAxesOf(camera.ViewRotation());
    const double forward[3] = {math::Abs(axes.forward.x), math::Abs(axes.forward.y),
                               math::Abs(axes.forward.z)};
    // 보는 방향에 가장 가까운 축이 평면의 법선이다(나머지 둘이 평면 축).
    uint32 normal = 0;
    for (uint32 axis = 1; axis < 3; ++axis) {
        if (forward[axis] > forward[normal]) {
            normal = axis;
        }
    }

    uint32 plane[2] = {0, 0};
    uint32 count = 0;
    for (uint32 axis = 0; axis < 3; ++axis) {
        if (axis != normal) {
            plane[count++] = axis;
        }
    }

    const double halfWidth = unitsPerPixel * static_cast<double>(pixelSize.x) * 0.5;
    const double halfHeight = unitsPerPixel * static_cast<double>(pixelSize.y) * 0.5;
    const double right[3] = {axes.right.x, axes.right.y, axes.right.z};
    const double up[3] = {axes.up.x, axes.up.y, axes.up.z};
    const Vec3d center = camera.ortho.location;
    const double centers[3] = {center.x, center.y, center.z};
    double half[3] = {0.0, 0.0, 0.0};
    for (const uint32 axis : plane) {
        half[axis] =
            math::Abs(right[axis]) * halfWidth + math::Abs(up[axis]) * halfHeight + spacing;
    }

    const int64 maxLines =
        static_cast<int64>(math::Max(pixelSize.x, pixelSize.y) / EditorViewportOrthoGridMinPixels) +
        OrthoExtraLines;
    const GridAxisColor gray{GridGray, GridGray, GridGray};
    for (uint32 line = 0; line < 2; ++line) {
        // along 축 방향으로 뻗는 선을 across 축 좌표마다 놓는다.
        const uint32 along = plane[line];
        const uint32 across = plane[1 - line];
        const int64 first =
            static_cast<int64>(math::Ceil((centers[across] - half[across]) / spacing));
        const int64 last =
            static_cast<int64>(math::Floor((centers[across] + half[across]) / spacing));
        if (last - first + 1 > maxLines) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (int64 index = first; index <= last; ++index) {
            double startValues[3] = {0.0, 0.0, 0.0};
            double endValues[3] = {0.0, 0.0, 0.0};
            startValues[along] = centers[along] - half[along];
            endValues[along] = centers[along] + half[along];
            startValues[across] = static_cast<double>(index) * spacing;
            endValues[across] = startValues[across];
            uint32 color = 0;
            if (index == 0) {
                color = GridColor(GridAxisFull[along], GridAlphaByte(1.0f));
            } else {
                const float alpha = index % GridTierLines == 0 ? OrthoMajorAlpha : OrthoMinorAlpha;
                color = GridColor(gray, GridAlphaByte(alpha));
            }

            if (auto added =
                    out.AddLine(render::RenderDepthGroup::World,
                                {Vec3d(startValues[0], startValues[1], startValues[2]),
                                 Vec3d(endValues[0], endValues[1], endValues[2]), color, 0.0f});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

double EditorViewportPerspectiveGridSpacing(double height) noexcept {
    double spacing = GridBaseSpacing;
    if (!math::IsFinite(height)) {
        return spacing;
    }

    const double distance = math::Abs(height);
    while (distance >= spacing * GridHeightPerSpacing && spacing < GridMaxSpacing) {
        spacing *= GridTierScale;
    }

    return spacing;
}

double EditorViewportOrthoGridSpacing(double unitsPerPixel) noexcept {
    double spacing = 1.0;
    if (!math::IsFinite(unitsPerPixel)) {
        return spacing;
    }

    const double wanted = math::Abs(unitsPerPixel) * EditorViewportOrthoGridMinPixels;
    while (spacing < wanted && spacing < GridMaxSpacing) {
        spacing *= GridTierScale;
    }

    return spacing;
}

Result<void> AppendEditorViewportGrid(const EditorViewportCamera& camera, IntVec2 pixelSize,
                                      SceneViewElements& out) noexcept {
    const EditorViewportTransform& transform = camera.Transform();
    if (pixelSize.x <= 0 || pixelSize.y <= 0 || !math::IsFinite(transform.location.x) ||
        !math::IsFinite(transform.location.y) || !math::IsFinite(transform.location.z) ||
        !math::IsFinite(camera.orthoZoom)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return camera.IsPerspective() ? AppendPerspectiveGrid(camera, out)
                                  : AppendOrthoGrid(camera, pixelSize, out);
}

} // namespace rocks::editor
