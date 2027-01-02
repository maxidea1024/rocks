#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Attenuation/ShapeAttenuation.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Gameplay/Components/HapticComponent.h>
#include <World/Editor/EditorFalloffArea.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/Primitives/ShapeLineList.h>

// 에디터 뷰포트에서 진동을 보여 주는 부분이다(Docs/Design/InputActions 10.7절).
namespace rocks {

namespace haptic_component_editor_cpp {

namespace {

// 자동으로 재생하지 않는 진동의 아이콘 색이다(AudioComponent와 같다).
constexpr Color ManualHapticTint = Color(128, 128, 128);

EditorFalloffShape FalloffShapeOf(AttenuationShape shape) noexcept {
    switch (shape) {
    case AttenuationShape::Capsule:
        return EditorFalloffShape::Capsule;
    case AttenuationShape::Box:
        return EditorFalloffShape::Box;
    case AttenuationShape::Cone:
        return EditorFalloffShape::Cone;
    case AttenuationShape::Sphere:
        break;
    }

    return EditorFalloffShape::Sphere;
}

} // namespace

} // namespace haptic_component_editor_cpp

AssetId HapticComponent::EditorSprite() const noexcept {
    return editor_sprites::HapticComponent;
}

Color HapticComponent::EditorSpriteTint() const noexcept {
    using namespace haptic_component_editor_cpp;
    return autoActivate ? Color::White() : ManualHapticTint;
}

void HapticComponent::AppendEditorSelectionLines(ShapeLineList& lines) const noexcept {
    using namespace haptic_component_editor_cpp;
    const ShapeAttenuationSettings* settings =
        overrideAttenuation ? &attenuationOverrides : attenuation_.Get();
    // 잘못된 값으로는 재생하지 않으므로 범위도 없다.
    if (settings == nullptr || !ValidateShapeAttenuation(settings->View())) {
        return;
    }

    EditorFalloffArea area;
    area.shape = FalloffShapeOf(settings->shape);
    area.extents = settings->shapeExtents;
    area.falloffDistance = settings->falloffDistance;
    area.coneOffset = settings->coneOffset;
    area.coneSphereRadius = settings->coneSphereRadius;
    area.coneSphereFalloffDistance = settings->coneSphereFalloffDistance;
    AppendEditorFalloffArea(lines, area, WorldLocation(), WorldQuaternion());
}

} // namespace rocks

#endif
