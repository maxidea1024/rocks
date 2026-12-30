#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

Rotator<double> EditorViewportCamera::ViewRotation() const noexcept {
    return IsPerspective() ? perspective.rotation : EditorViewportOrthoRotation(type);
}

Rotator<double> EditorViewportOrthoRotation(EditorViewportType type) noexcept {
    // UE EditorViewportClient.cpp CalcSceneView의 직교 ViewRotationMatrix 열(오른쪽·위·앞)을
    // Rotator로 옮긴 값이다(37.11절 2).
    switch (type) {
    case EditorViewportType::Top:
        return Rotator<double>(-90.0, 180.0, 0.0);
    case EditorViewportType::Bottom:
        return Rotator<double>(90.0, 0.0, 0.0);
    case EditorViewportType::Left:
        return Rotator<double>(0.0, -90.0, 0.0);
    case EditorViewportType::Right:
        return Rotator<double>(0.0, 90.0, 0.0);
    case EditorViewportType::Front:
        return Rotator<double>(0.0, 180.0, 0.0);
    case EditorViewportType::Back:
    case EditorViewportType::Perspective:
        break;
    }

    return Rotator<double>();
}

EditorViewportAxes EditorViewportAxesOf(const Rotator<double>& rotation) noexcept {
    return EditorViewportAxes{rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                              rotation.RotateVector(Vec3d(0.0, 1.0, 0.0)),
                              rotation.RotateVector(Vec3d(0.0, 0.0, 1.0))};
}

} // namespace rocks::editor
