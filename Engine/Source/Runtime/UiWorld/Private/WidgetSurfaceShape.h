#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiWorld/WidgetGeometryMode.h>
#include <WorldIntegration/Meshes/SceneMesh.h>

namespace rocks::ui {

// 원통 조각의 값이다. 원의 중심은 로컬 x = apothem이고 호는 x ≤ 0 쪽으로 휜다.
struct CylinderArc {
    double angle = 0.0;
    double radius = 0.0;
    double apothem = 0.0;
    double chord = 0.0;
};

// arcLength는 호의 길이(cm), degrees는 도는 각이다(1–180).
ROCKS_UIWORLD_API CylinderArc MakeCylinderArc(double arcLength, double degrees) noexcept;

// 월드 위젯 면의 모양이다. 값이 같으면 메시도 같다.
struct WidgetSurfaceShape {
    // 한 픽셀이 1 cm다.
    Vec2 size{};
    Vec2 pivot{};
    WidgetGeometryMode mode = WidgetGeometryMode::Plane;
    // 원통일 때만 쓴다(평면이면 0으로 둔다).
    float arcDegrees = 0.0f;

    bool operator==(const WidgetSurfaceShape&) const noexcept = default;
};

// 모양의 장면 메시를 만든다(UE FWidget3DSceneProxy::GetDynamicMeshElements — Docs/Design/UiToolkit
// 53.11.7절 UH6e3). 앞면은 +X, UI의 오른쪽은 -Y, 아래쪽은 -Z다. 평면은 삼각형 둘, 원통은 각에 따라
// 4–32 조각이다. 오류: 크기가 0이면 InvalidArgument, 할당 실패.
ROCKS_UIWORLD_API Result<SharedPtr<SceneMesh>>
MakeWidgetSurfaceMesh(const WidgetSurfaceShape& shape) noexcept;

} // namespace rocks::ui
