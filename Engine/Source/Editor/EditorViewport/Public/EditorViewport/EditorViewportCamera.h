#pragma once

#include <Base/Types.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks::editor {

// viewport 보기 종류다(Docs/Design/RocksStrata 37.11절 2 — UE ELevelViewportType의 원근과 여섯
// 직교, Freelook 직교는 없다). Top은 UE LVT_OrthoXY, Bottom LVT_OrthoNegativeXY, Left LVT_OrthoXZ,
// Right LVT_OrthoNegativeXZ, Front LVT_OrthoNegativeYZ, Back LVT_OrthoYZ다.
enum class EditorViewportType : uint8 {
    Perspective,
    Top,
    Bottom,
    Left,
    Right,
    Front,
    Back
};

// 기본 수평 화각(도 — UE ViewFOV 기본)이다.
inline constexpr double EditorViewportDefaultFov = 90.0;
// 원근의 가까운 평면 기본값이다. 0은 엔진 설정 world.camera.near_clip_plane을 따른다는 뜻이다(UE
// FEditorViewportClient::GetNearClipPlane).
inline constexpr double EditorViewportDefaultNearPlane = 0.0;
// 직교 확대 기본값과 범위다(UE DEFAULT_ORTHOZOOM, MinimumOrthographicZoom, MAX_ORTHOZOOM).
inline constexpr double EditorViewportDefaultOrthoZoom = 10000.0;
inline constexpr double EditorViewportMinOrthoZoom = 250.0;
inline constexpr double EditorViewportMaxOrthoZoom = 1.0e25;
// 직교 한 픽셀의 월드 길이 = 확대 ÷ 이 값(cm)이다(UE GetOrthoUnitsPerPixel = 확대 ÷ (폭 × 15) ×
// 폭 ÷ 500 — r.Editor.AlignedOrthoZoom 기본 켬).
inline constexpr double EditorViewportOrthoZoomDivisor = 7500.0;

// 카메라 변환이다(UE FViewportCameraTransform): 위치(cm), 회전(UE pitch·yaw·roll 도), orbit 중심
// LookAt(cm).
struct EditorViewportTransform {
    Vec3d location{};
    Rotator<double> rotation{};
    Vec3d lookAt{};
};

// 편집 카메라 값이다(Docs/Design/RocksStrata 37.11절 2). 원근 변환과 직교 변환을 따로 갖는다(UE
// ViewTransformPerspective·ViewTransformOrthographic — 보기 종류를 바꿔도 각자 자리를 지킨다). 직교
// 변환의 회전은 쓰지 않는다(보기 종류가 정한다 — EditorViewportOrthoRotation).
//
// 사용 예:
//   EditorViewportCamera camera;                 // UE 기본 원근 (0, 1024, 512), (-15, -90, 0)
//   camera.type = EditorViewportType::Top;
//   const Vec3d at = camera.ViewLocation();      // 직교 위치(원점)
//   const double cm = camera.OrthoUnitsPerPixel();  // 10000 / 7500
struct EditorViewportCamera {
    EditorViewportType type = EditorViewportType::Perspective;
    EditorViewportTransform perspective{Vec3d(0.0, 1024.0, 512.0),
                                        Rotator<double>(-15.0, -90.0, 0.0), Vec3d()};
    EditorViewportTransform ortho{};
    // 원근 수평 화각(도)이다.
    double fovDegrees = EditorViewportDefaultFov;
    // 원근의 가까운 평면(cm)이다. 이보다 가까운 것은 잘린다. 0 이하면 엔진 설정을 따른다. 실제
    // 거리는 ResolvePerspectiveNearClipPlane(nearPlane)이다.
    double nearPlane = EditorViewportDefaultNearPlane;
    // 직교 확대다([EditorViewportMinOrthoZoom, EditorViewportMaxOrthoZoom]).
    double orthoZoom = EditorViewportDefaultOrthoZoom;

    bool IsPerspective() const noexcept {
        return type == EditorViewportType::Perspective;
    }

    // 지금 보기 종류의 변환이다.
    const EditorViewportTransform& Transform() const noexcept {
        return IsPerspective() ? perspective : ortho;
    }

    EditorViewportTransform& Transform() noexcept {
        return IsPerspective() ? perspective : ortho;
    }

    Vec3d ViewLocation() const noexcept {
        return Transform().location;
    }

    // 렌더 회전이다(원근은 변환의 회전, 직교는 보기 종류의 고정 회전).
    ROCKS_EDITORVIEWPORT_API Rotator<double> ViewRotation() const noexcept;

    // 직교 한 픽셀의 월드 길이(cm)다.
    double OrthoUnitsPerPixel() const noexcept {
        return orthoZoom / EditorViewportOrthoZoomDivisor;
    }
};

// 카메라 축이다(앞·화면 오른쪽·화면 위 — 단위 벡터).
struct EditorViewportAxes {
    Vec3d forward{};
    Vec3d right{};
    Vec3d up{};
};

// 직교 보기 종류의 회전이다(37.11절 2 테이블 — UE CalcSceneView의 ViewRotationMatrix와 같은 축).
// Perspective는 0 회전이다.
//   EditorViewportOrthoRotation(EditorViewportType::Top);
//   // (-90, 180, 0): 앞 -Z, 오른쪽 -Y, 위 -X
ROCKS_EDITORVIEWPORT_API Rotator<double>
EditorViewportOrthoRotation(EditorViewportType type) noexcept;

// 회전의 카메라 축이다(UE FRotationMatrix의 X·Y·Z 축 — 앞·오른쪽·위).
ROCKS_EDITORVIEWPORT_API EditorViewportAxes
EditorViewportAxesOf(const Rotator<double>& rotation) noexcept;

} // namespace rocks::editor
