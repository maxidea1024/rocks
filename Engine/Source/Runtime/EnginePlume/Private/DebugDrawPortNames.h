#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// DebugDrawPort의 이름·판·성분 수다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.2절 — UE NiagaraDataInterfaceDebugDraw.cpp의 이름 그대로). 서술 테이블과 실행 객체가 같이
// 쓴다.
namespace rocks::debug_draw_port {

inline constexpr StringView Type = "DebugDrawPort";
inline constexpr StringView MemberPin = "DebugDrawInterface";
// 지속 함수의 서명 specifier(접두 — UE FunctionSpecifiers "Identifier")다. 번역기가 더하는 key
// specifier는 Plume PlumeCompilerTagKeySpecifier다.
inline constexpr StringView IdentifierSpecifier = "Identifier";

inline constexpr StringView DrawLine = "DrawLine";
inline constexpr StringView DrawRectangle = "DrawRectangle";
inline constexpr StringView DrawCircle = "DrawCircle";
inline constexpr StringView DrawBox = "DrawBox";
inline constexpr StringView DrawSphere = "DrawSphere";
inline constexpr StringView DrawCylinder = "DrawCylinder";
inline constexpr StringView DrawCone = "DrawCone";
inline constexpr StringView DrawTorus = "DrawTorus";
inline constexpr StringView DrawCoordinateSystem = "DrawCoordinateSystem";
inline constexpr StringView DrawGrid2D = "DrawGrid2D";
inline constexpr StringView DrawGrid3D = "DrawGrid3D";

inline constexpr StringView DrawLinePersistent = "DrawLinePersistent";
inline constexpr StringView DrawRectanglePersistent = "DrawRectanglePersistent";
inline constexpr StringView DrawCirclePersistent = "DrawCirclePersistent";
inline constexpr StringView DrawBoxPersistent = "DrawBoxPersistent";
inline constexpr StringView DrawSpherePersistent = "DrawSpherePersistent";
inline constexpr StringView DrawCylinderPersistent = "DrawCylinderPersistent";
inline constexpr StringView DrawConePersistent = "DrawConePersistent";
inline constexpr StringView DrawTorusPersistent = "DrawTorusPersistent";
inline constexpr StringView DrawCoordinateSystemPersistent = "DrawCoordinateSystemPersistent";
inline constexpr StringView DrawGrid2DPersistent = "DrawGrid2DPersistent";
inline constexpr StringView DrawGrid3DPersistent = "DrawGrid3DPersistent";

// 함수 판이다(UE FNiagaraDebugDrawDIFunctionVersion::LatestVersion = AddedSphereExtraRotation).
inline constexpr uint32 FunctionVersion = 6;

// 즉시 함수의 펼친 입력 성분 수다(VM slot — Execute 1을 포함한다. vec3 3, vec2 2, color·quat 4,
// float·int·bool 1).
inline constexpr uint32 LineInputs = 1 + 3 + 3 + 4;
inline constexpr uint32 RectangleInputs = 1 + 3 + 3 + 3 + 2 + 1 + 1 + 4 + 1;
inline constexpr uint32 CircleInputs = 1 + 3 + 3 + 3 + 1 + 1 + 4;
inline constexpr uint32 BoxInputs = 1 + 3 + 4 + 3 + 4;
inline constexpr uint32 SphereInputs = 1 + 3 + 1 + 1 + 4;
inline constexpr uint32 CylinderInputs = 1 + 3 + 3 + 1 + 1 + 1 + 1 + 4;
inline constexpr uint32 ConeInputs = 1 + 3 + 3 + 1 + 1 + 1 + 1 + 1 + 4;
inline constexpr uint32 TorusInputs = 1 + 3 + 3 + 1 + 1 + 1 + 1 + 4;
inline constexpr uint32 CoordinateSystemInputs = 1 + 3 + 4 + 1;
inline constexpr uint32 Grid2DInputs = 1 + 3 + 4 + 2 + 1 + 1 + 4;
inline constexpr uint32 Grid3DInputs = 1 + 3 + 4 + 3 + 1 + 1 + 1 + 4;

// 지속 함수의 펼친 입력 성분 수다(좌표 공간·축 enum 1).
inline constexpr uint32 LinePersistentInputs = 3 + 1 + 3 + 1 + 4;
inline constexpr uint32 RectanglePersistentInputs =
    3 + 1 + 3 + 1 + 2 + 1 + 3 + 3 + 1 + 1 + 1 + 1 + 4;
inline constexpr uint32 CirclePersistentInputs = 3 + 1 + 3 + 1 + 1 + 3 + 3 + 1 + 1 + 4;
inline constexpr uint32 BoxPersistentInputs = 3 + 1 + 3 + 1 + 3 + 1 + 3 + 1 + 1 + 4;
inline constexpr uint32 SpherePersistentInputs =
    3 + 1 + 3 + 1 + 1 + 1 + 1 + 1 + 1 + 3 + 1 + 4 + 3 + 1 + 4;
inline constexpr uint32 CylinderPersistentInputs =
    3 + 1 + 3 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 1 + 3 + 1 + 1 + 4;
inline constexpr uint32 ConePersistentInputs = 3 + 1 + 3 + 1 + 1 + 1 + 3 + 1 + 3 + 1 + 1 + 4;
inline constexpr uint32 TorusPersistentInputs = 3 + 1 + 3 + 1 + 1 + 1 + 3 + 1 + 3 + 1 + 1 + 4;
inline constexpr uint32 CoordinateSystemPersistentInputs = 3 + 1 + 3 + 1 + 4 + 1 + 1;
inline constexpr uint32 Grid2DPersistentInputs = 3 + 1 + 3 + 1 + 4 + 1 + 2 + 1 + 1 + 4;
inline constexpr uint32 Grid3DPersistentInputs = 3 + 1 + 3 + 1 + 4 + 1 + 3 + 1 + 1 + 1 + 4;

} // namespace rocks::debug_draw_port
