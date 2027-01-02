#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class ShapeLineList;

// 거리에 따라 약해지는 범위의 모양이다.
enum class EditorFalloffShape : uint8 {
    // extents.x가 반경이다.
    Sphere,
    // extents.x가 반 높이, extents.y가 반경이다.
    Capsule,
    // extents가 반 크기다.
    Box,
    // extents는 길이, 안쪽 반각(도), 바깥까지 더 벌어지는 각(도)이다.
    Cone
};

// 고른 컴포넌트가 에디터 뷰포트에 그리는 감쇠 범위다(Docs/Design/InputActions 10.7절). 소리와
// 진동이 저마다의 감쇠 설정에서 모양과 크기만 옮겨 쓴다. 크기는 cm다.
struct EditorFalloffArea {
    EditorFalloffShape shape = EditorFalloffShape::Sphere;
    Vec3 extents;
    // 안쪽 모양 밖으로 약해져 사라질 때까지의 거리다.
    float falloffDistance = 0.0f;
    // 원뿔의 꼭짓점을 뒤로 물리는 거리와, 꼭짓점 둘레의 구다. 다른 모양은 쓰지 않는다.
    float coneOffset = 0.0f;
    float coneSphereRadius = 0.0f;
    float coneSphereFalloffDistance = 0.0f;
};

// area의 선을 lines에 넣는다(UE FAudioComponentVisualizer, FForceFeedbackComponentVisualizer).
// 약해지기 시작하는 안쪽과 끝나는 바깥을 두 색으로, 둘이 같으면 바깥 색 하나로 그린다. 컴포넌트의
// scale은 감쇠에 쓰지 않으므로 받지 않는다.
//
// 사용 예(AppendEditorSelectionLines 안에서):
//   EditorFalloffArea area;
//   area.extents = Vec3(400.0f, 0.0f, 0.0f);
//   area.falloffDistance = 3600.0f;
//   AppendEditorFalloffArea(lines, area, WorldLocation(), WorldQuaternion());
ROCKS_WORLD_API void AppendEditorFalloffArea(ShapeLineList& lines, const EditorFalloffArea& area,
                                             const Vec3d& position, const Quatd& rotation) noexcept;

} // namespace rocks

#endif
