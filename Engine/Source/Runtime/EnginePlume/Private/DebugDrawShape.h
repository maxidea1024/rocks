#pragma once

#include <Base/Types.h>

namespace rocks {

// DebugDrawPort 지속 도형의 종류다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.5절 — UE UNiagaraDataInterfaceDebugDraw::ShapeId 차례).
enum class DebugDrawShape : uint8 {
    Box,
    Circle,
    CoordinateSystem,
    Grid2D,
    Grid3D,
    Line,
    Sphere,
    Cylinder,
    Cone,
    Rectangle,
    Torus,
};

} // namespace rocks
