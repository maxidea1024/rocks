#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 편집기 viewport가 World의 PlumeWorldSubsystem에 넣는 시점이다(UE
// GCurrentLevelEditingViewportClient의 view transform·FOV·viewport 크기 —
// Docs/Design/Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md 9.18.7절, PUD330). player 카메라가
// 없는 World에서 CameraPort가 읽는다. 위치는 cm, 회전은 도, fov는 수평 도, viewportSize는
// pixel(가로, 세로)이다.
//
// 사용 예(편집기 viewport가 프레임마다):
//   PlumeEditorView view;
//   view.location = viewportLocation;
//   view.rotation = viewportRotation;
//   view.viewportSize = Vec2(1280.0f, 720.0f);
//   (void)plume->SetEditorView(view);
struct PlumeEditorView {
    Vec3d location;
    Rotator<double> rotation;
    double fov = 90.0;
    Vec2 viewportSize;
};

} // namespace rocks

#endif
