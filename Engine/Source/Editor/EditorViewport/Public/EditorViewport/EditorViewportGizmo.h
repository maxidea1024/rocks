#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 편집 viewport transform gizmo다(Docs/Design/RocksStrata 42.8절 — UE 5.8 TRS gizmo 모양·치수,
// STD244·STD250). 계산만 한다: 그리기는 편집 단순 요소(Foreground 삼각형·선), 잡기는 화면 거리
// 판정이다. 선택·쓰기는 쓰는 쪽(레벨 편집기 LevelViewportGizmo)이 한다.
namespace rocks::editor {

class EditorViewportProjection;
// EditorFramework 셸 장면 서비스의 view 요소 목록이다(EditorViewportGrid.h와 같다).
class SceneViewElements;

// gizmo 모드다(UE Q·W·E·R — WM_None·WM_Translate·WM_Rotate·WM_Scale). Select는 gizmo가 없다(부위가
// 없어 그리기·잡기가 아무것도 하지 않는다 — Docs/Design/RocksStrata 42.8절 5 STD277).
enum class EditorViewportGizmoMode : uint8 {
    Select,
    Translate,
    Rotate,
    Scale
};

// gizmo 좌표계다(UE COORD_World·COORD_Local·COORD_Parent — Ctrl+`). Parent는 붙은 부모의 축이고
// 부모가 없으면 World와 같다(42.8절 9). 크기 모드는 늘 Local이다(쓰는 쪽이 틀을 actor 축으로 준다).
enum class EditorViewportGizmoSpace : uint8 {
    World,
    Local,
    Parent
};

// gizmo 부위다(UE ETransformGizmoPartIdentifier의 축·평면·화면·arcball·균일).
enum class EditorViewportGizmoPart : uint8 {
    None,
    TranslateX,
    TranslateY,
    TranslateZ,
    TranslateXY,
    TranslateYZ,
    TranslateXZ,
    TranslateScreen,
    RotateX,
    RotateY,
    RotateZ,
    RotateScreen,
    RotateArcball,
    ScaleX,
    ScaleY,
    ScaleZ,
    ScaleXY,
    ScaleYZ,
    ScaleXZ,
    ScaleUniform
};

// gizmo 틀이다: 원점(pivot, cm)과 세 축(단위·서로 수직 — World면 world 축, Local이면 actor 축).
struct EditorViewportGizmoFrame {
    Vec3d origin{};
    Vec3d axisX = Vec3d::UnitX();
    Vec3d axisY = Vec3d::UnitY();
    Vec3d axisZ = Vec3d::UnitZ();
};

// 그리기·잡기 입력이다. dpiScale은 논리 픽셀당 물리 픽셀이다(UE DPI 배율 — 치수가 논리 픽셀이다).
struct EditorViewportGizmoState {
    EditorViewportGizmoMode mode = EditorViewportGizmoMode::Translate;
    EditorViewportGizmoFrame frame{};
    // 커서가 올라간 부위다(끄는 중이 아닐 때 주황).
    EditorViewportGizmoPart hovered = EditorViewportGizmoPart::None;
    // 끄는 부위다(None이 아니면 그 부위만 노랑으로 그린다 — 42.8절 3. 평면·균일 크기는 함께
    // 움직이는 축도 자기 색으로 그린다 — STD287).
    EditorViewportGizmoPart active = EditorViewportGizmoPart::None;
    // 크기 끌기에서 축(X·Y·Z)마다 끈 물리 픽셀이다(42.8절 8 — 그 축 머리가 이만큼 옮겨 간다, 음수면
    // 줄인다). 끌지 않으면 0이다.
    Vec3d scaleDrag{};
    float dpiScale = 1.0f;
    // 축 길이와 고리 반지름에 곱하는 비다(42.11절 1 gizmoScale — UE AxisSizeMultiplier). 굵기와
    // 평면·가운데 손잡이는 그대로다.
    float axisScale = 1.0f;
    // 그리지도 맞히지도 않을 부위다(EditorViewportGizmoPartBit의 합 — 대상이 쓰지 않는 부위).
    uint32 hiddenParts = 0;
};

// 부위 하나의 비트다(EditorViewportGizmoState::hiddenParts).
//
// 사용 예:
//   state.hiddenParts |= EditorViewportGizmoPartBit(EditorViewportGizmoPart::TranslateZ);
constexpr uint32 EditorViewportGizmoPartBit(EditorViewportGizmoPart part) noexcept {
    return uint32(1) << static_cast<uint32>(part);
}

// UE GetSizeCoefficient()다(요소 단위 → 논리 픽셀 배율).
inline constexpr double EditorViewportGizmoSizeCoefficient = 1.5;
// axisScale의 범위다(UE Gizmo Scale 칸).
inline constexpr float EditorViewportGizmoMinScale = 0.1f;
inline constexpr float EditorViewportGizmoMaxScale = 10.0f;
// 잡기 화면 거리 문턱(논리 픽셀 — UE FTransformGizmoStyle::PixelHitDistanceThreshold)이다.
inline constexpr double EditorViewportGizmoHitThreshold = 15.0;

// state의 gizmo를 out의 Foreground에 더한다(42.8절 1·3). 뒷면은 버리고 부위는 먼 것부터 낸다(편집
// 합성은 Foreground를 깊이 없이 낸 순서로 겹친다). 오류: 틀이 유한하지 않거나 원점이 원근 눈 앞이
// 아니면 아무것도 더하지 않고 성공이다(그 view에 gizmo가 보이지 않는다), 할당 실패는 그
// 오류다(그때까지 더한 것은 남는다 — 부르는 쪽이 목록을 버린다).
//
// 사용 예(view 공급자):
//   auto projection = EditorViewportProjection::Make(camera, pixelSize);
//   if (projection) { return AppendEditorViewportGizmo(*projection, state, out); }
ROCKS_EDITORVIEWPORT_API Result<void>
AppendEditorViewportGizmo(const EditorViewportProjection& projection,
                          const EditorViewportGizmoState& state, SceneViewElements& out) noexcept;

// pixel(물리 픽셀)이 잡는 부위다(42.8절 1 — 보이는 부위 중 화면 거리가 문턱 안이고 가장 가까운
// 것, 같으면 앞 순서. 회전 모드 arcball은 다른 것이 없을 때만). 없으면 None이다. state의 hovered·
// active는 보지 않는다.
ROCKS_EDITORVIEWPORT_API EditorViewportGizmoPart
HitTestEditorViewportGizmo(const EditorViewportProjection& projection,
                           const EditorViewportGizmoState& state, const Vec2d& pixel) noexcept;

// 부위가 속한 모드다(None은 Translate).
ROCKS_EDITORVIEWPORT_API EditorViewportGizmoMode
EditorViewportGizmoModeOf(EditorViewportGizmoPart part) noexcept;

} // namespace rocks::editor
