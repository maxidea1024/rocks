#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

enum class GameplayDebuggerShapeKind : uint8 {
    Point,
    Segment,
    Arrow,
    Box,
    Cylinder,
    Capsule,
    Cone,
    Circle,
    Polygon
};

// 보고서에 든 도형 하나다(Docs/Design/GameplayDebugger 3.1절, UE FGameplayDebuggerShape). 뜻이 있는
// 칸은 종류마다 다르다. GameplayDebuggerReport의 Add 함수가 만든다.
struct GameplayDebuggerShape {
    GameplayDebuggerShapeKind kind = GameplayDebuggerShapeKind::Point;
    Color color;
    // Segment와 Arrow는 시작이고 나머지는 중심이다. Cone은 꼭짓점이다.
    Vec3d location{};
    // Segment와 Arrow의 끝, Box의 반 크기, Cone의 방향, Circle의 법선이다. Cylinder와 Capsule은 z가
    // 반 높이다.
    Vec3d extent{};
    // Box와 Capsule의 회전이다.
    Quatd rotation = Quatd::Identity();
    // 반지름이다. Arrow는 촉의 크기, Cone은 길이다.
    float radius = 0.0f;
    // Polygon의 꼭짓점이다. GameplayDebuggerReport::VerticesOf로 읽는다.
    usize firstVertex = 0;
    usize vertexCount = 0;
};

} // namespace rocks
