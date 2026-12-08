#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 렌즈의 물리 한계다(UE FCameraLensSettings — 37.11.1절). 초점 거리(focal length)·최소 초점
// 거리는 mm, 조리개는 f-number다. 기본은 UE 생성자 값(50 mm 단렌즈 f/2)이다.
ROCKS_STRUCT()
struct CameraLensSettings {
    ROCKS_GENERATED_BODY()

    static constexpr double DefaultFocalLength = 50.0;
    static constexpr double DefaultFStop = 2.0;
    static constexpr double DefaultMinimumFocusDistance = 15.0;
    // UE FPostProcessSettings::kDefaultDepthOfFieldBladeCount다.
    static constexpr int32 DefaultDiaphragmBladeCount = 5;

    ROCKS_PROPERTY(Edit, Category = "Lens", Min = 0.001, Help = "Minimum focal length, in mm.")
    double minFocalLength = DefaultFocalLength;
    ROCKS_PROPERTY(Edit, Category = "Lens", Min = 0.001, Help = "Maximum focal length, in mm.")
    double maxFocalLength = DefaultFocalLength;
    ROCKS_PROPERTY(Edit, Category = "Lens",
                   Help = "Minimum aperture f-number (2.8 for an f/2.8 lens).")
    double minFStop = DefaultFStop;
    ROCKS_PROPERTY(Edit, Category = "Lens", Help = "Maximum aperture f-number.")
    double maxFStop = DefaultFStop;
    ROCKS_PROPERTY(Edit, Category = "Lens",
                   Help = "Shortest distance this lens can focus on, in mm.")
    double minimumFocusDistance = DefaultMinimumFocusDistance;
    ROCKS_PROPERTY(Edit, Category = "Lens", Min = 1, Max = 2,
                   Help = "Squeeze factor for anamorphic lenses.")
    double squeezeFactor = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Lens", Min = 4, Max = 16,
                   Help = "Number of blades of the diaphragm.")
    int32 diaphragmBladeCount = DefaultDiaphragmBladeCount;

    // 일곱 필드가 모두 같은지다(UE operator== — 프리셋 이름 찾기).
    friend bool operator==(const CameraLensSettings& left,
                           const CameraLensSettings& right) noexcept {
        return left.minFocalLength == right.minFocalLength &&
               left.maxFocalLength == right.maxFocalLength && left.minFStop == right.minFStop &&
               left.maxFStop == right.maxFStop &&
               left.minimumFocusDistance == right.minimumFocusDistance &&
               left.squeezeFactor == right.squeezeFactor &&
               left.diaphragmBladeCount == right.diaphragmBladeCount;
    }
};

} // namespace rocks
