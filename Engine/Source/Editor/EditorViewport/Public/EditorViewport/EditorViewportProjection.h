#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

// 편집 viewport 투영이다(Docs/Design/RocksStrata 42.8절 2 — UE FSceneView WorldToPixel·
// DeprojectScreenToWorld). 렌더러 view 채우기(37.11절 4 — 원근 수평 화각, 직교 OrthoUnitsPerPixel ×
// 폭)와 같은 식이다. 픽셀은 물리 픽셀(viewport 왼쪽 위 0, 오른쪽 x·아래 y)이다.
//
// 사용 예(gizmo 잡기):
//   auto projection = EditorViewportProjection::Make(camera, view.PixelSize());
//   if (projection) {
//       const Optional<Vec2d> at = projection->WorldToPixel(pivot);
//       const Ray<double> ray = projection->PixelToRay(cursor);
//   }
class ROCKS_EDITORVIEWPORT_API EditorViewportProjection {
public:
    // camera와 물리 픽셀 크기로 투영을 만든다. 크기가 0 이하거나 카메라 값(위치·회전·화각·확대)이
    // 유한하지 않거나 화각이 (0, 180) 밖이면 빈 값이다(그 view에는 gizmo가 없다).
    static Optional<EditorViewportProjection> Make(const EditorViewportCamera& camera,
                                                   IntVec2 pixelSize) noexcept;

    bool IsPerspective() const noexcept {
        return perspective_;
    }

    // 눈 위치다(원근 카메라 위치, 직교는 화면 가운데의 카메라 위치).
    const Vec3d& ViewLocation() const noexcept {
        return location_;
    }

    const EditorViewportAxes& Axes() const noexcept {
        return axes_;
    }

    // point 쪽 보는 방향(단위)이다. 원근은 눈에서 point로(같은 자리면 앞), 직교는 앞이다.
    Vec3d ViewDirectionTo(const Vec3d& point) const noexcept;

    // world 점의 픽셀 자리다. 원근에서 눈 앞(앞 거리 > 0.01 cm)이 아니면 빈 값이다.
    Optional<Vec2d> WorldToPixel(const Vec3d& point) const noexcept;

    // 픽셀 자리를 지나는 광선이다(원근은 눈에서, 직교는 화면 평면 뒤 37.11절 4 깊이 반 범위에서
    // 앞으로).
    Ray<double> PixelToRay(const Vec2d& pixel) const noexcept;

    // point 자리에서 물리 픽셀 하나의 world 길이(cm)다(원근 앞 거리 비례, 직교 일정). 눈 앞이
    // 아니면 0이다.
    double WorldPerPixel(const Vec3d& point) const noexcept;

    // 월드 점(행 벡터)을 clip 자리로 옮기는 행렬이다(37.19절 — 글자를 화면에 놓는 쪽이 쓴다).
    // x ÷ w와 y ÷ w는 WorldToPixel과 같은 자리이고(왼쪽 −1, 위 +1) 원근의 w는 앞 거리(cm)다.
    // 깊이는 담지 않는다(z = 0).
    Mat4d ViewProjection() const noexcept;

    IntVec2 PixelSize() const noexcept {
        return size_;
    }

private:
    EditorViewportProjection() noexcept = default;

    Vec3d location_{};
    EditorViewportAxes axes_{};
    IntVec2 size_{};
    // 원근 tan(수평 화각 ÷ 2)이다.
    double tanHalfFov_ = 1.0;
    // 직교 픽셀당 cm다.
    double unitsPerPixel_ = 1.0;
    bool perspective_ = true;
};

} // namespace rocks::editor
