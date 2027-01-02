#pragma once

#include <Attenuation/AttenuationTypes.h>
#include <Attenuation/ShapeAttenuation.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장하고 편집하는 모양 감쇠 설정이다(Docs/Design/InputActions 10.2절, UE
// FBaseAttenuationSettings). 기본값은 UE와 같다. 커브 에셋은 가리키지 못한다(값 struct라 객체
// 참조를 담지 않는다).
//
// 사용 예:
//   ShapeAttenuationSettings settings(allocator);
//   settings.falloffDistance = 1500.0f;
//   const float strength =
//       EvaluateShapeAttenuation(settings.View(), player, source, rotation, 1.0f);
ROCKS_STRUCT()
struct ROCKS_ATTENUATION_API ShapeAttenuationSettings {
    ROCKS_GENERATED_BODY()

    explicit ShapeAttenuationSettings(Allocator& allocator) noexcept : customCurve(allocator) {
    }

    // 계산에 넘길 값이다. 커브를 빌리므로 이 설정이 살아 있고 바뀌지 않는 동안만 쓴다.
    ShapeAttenuation View() const noexcept;

    // 깊은 사본이다(실패면 이것은 그대로다). 오류: 할당 실패.
    Result<void> TryCopyFrom(const ShapeAttenuationSettings& other) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", DisplayName = "Attenuation Function")
    AttenuationModel model = AttenuationModel::Linear;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", DisplayName = "Attenuation Shape")
    AttenuationShape shape = AttenuationShape::Sphere;
    // 성분의 뜻은 AttenuationShape의 값마다 다르다.
    ROCKS_PROPERTY(
        Edit, Category = "Attenuation Distance", Min = 0, Units = "Centimeters",
        Help = "Sphere: X = inner radius. Capsule: X = half height, Y = radius. Box: X, Y, Z = "
               "half extents. Cone: X = radius, Y = inner angle, Z = falloff angle (degrees).")
    Vec3 shapeExtents = Vec3(DefaultShapeAttenuationRadius, 0.0f, 0.0f);
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", Min = 0, Units = "Centimeters",
                   ShowIf = "shape == AttenuationShape::Cone",
                   Help = "Distance behind the origin at which the cone starts.")
    float coneOffset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", Min = 0, Units = "Centimeters",
                   ShowIf = "shape == AttenuationShape::Cone",
                   Help = "Radius of an extra sphere around the cone origin.")
    float coneSphereRadius = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", Min = 0, Units = "Centimeters",
                   ShowIf = "shape == AttenuationShape::Cone",
                   Help = "Distance over which the extra sphere fades out.")
    float coneSphereFalloffDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", Min = 0, Units = "Centimeters",
                   Help = "Distance outside the shape over which the strength fades out.")
    float falloffDistance = 3600.0f;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", DisplayName = "Attenuation At Max (dB)",
                   Min = -60, Max = 0, ShowIf = "model == AttenuationModel::NaturalSound",
                   Help = "Attenuation at the falloff distance.")
    float naturalSoundAttenuationDb = audio::DefaultNaturalSoundAttenuationDb;
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance", DisplayName = "Falloff Mode",
                   EnableIf = "naturalSoundAttenuationDb > -60",
                   ShowIf = "model == AttenuationModel::NaturalSound",
                   Help = "What happens beyond the falloff distance.")
    NaturalFalloffMode naturalSoundFalloffMode = NaturalFalloffMode::Continues;
    // model이 Custom일 때 쓴다(X = falloff로 나눈 거리, 값은 [0, 1]로 자른다).
    ROCKS_PROPERTY(Edit, Category = "Attenuation Distance",
                   DisplayName = "Custom Attenuation Curve",
                   ShowIf = "model == AttenuationModel::Custom",
                   Help = "Strength over the distance divided by the falloff distance.")
    TangentCurve customCurve;
};

} // namespace rocks
