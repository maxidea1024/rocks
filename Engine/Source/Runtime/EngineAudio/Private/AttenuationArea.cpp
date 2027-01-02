#include "AttenuationArea.h"

#include <Base/Compiler.h>
#include <World/Editor/EditorFalloffArea.h>

namespace rocks::engine_audio_detail {

AudioAttenuationArea AttenuationAreaOf(const SoundAttenuation& attenuation) noexcept {
    AudioAttenuationArea area;
    area.shape = attenuation.shape;
    area.extents = attenuation.shapeExtents;
    area.falloffDistance = attenuation.distance.falloffDistance;
    area.coneOffset = attenuation.coneOffset;
    area.coneSphereRadius = attenuation.coneSphereRadius;
    area.coneSphereFalloffDistance = attenuation.coneSphereFalloffDistance;
    return area;
}

#if ROCKS_WITH_EDITOR_DATA

namespace {

EditorFalloffShape FalloffShapeOf(SoundAttenuationShape shape) noexcept {
    switch (shape) {
    case SoundAttenuationShape::Capsule:
        return EditorFalloffShape::Capsule;
    case SoundAttenuationShape::Box:
        return EditorFalloffShape::Box;
    case SoundAttenuationShape::Cone:
        return EditorFalloffShape::Cone;
    case SoundAttenuationShape::Sphere:
        break;
    }

    return EditorFalloffShape::Sphere;
}

} // namespace

void AppendAttenuationArea(ShapeLineList& lines, const AudioAttenuationArea& area,
                           const Vec3d& position, const Quatd& rotation) noexcept {
    EditorFalloffArea shown;
    shown.shape = FalloffShapeOf(area.shape);
    shown.extents = area.extents;
    shown.falloffDistance = area.falloffDistance;
    shown.coneOffset = area.coneOffset;
    shown.coneSphereRadius = area.coneSphereRadius;
    shown.coneSphereFalloffDistance = area.coneSphereFalloffDistance;
    AppendEditorFalloffArea(lines, shown, position, rotation);
}

#endif

} // namespace rocks::engine_audio_detail
