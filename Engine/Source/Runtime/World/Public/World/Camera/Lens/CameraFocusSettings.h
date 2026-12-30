#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <World/Camera/Lens/CameraFocusMethod.h>
#include <World/Camera/Lens/CameraTrackingFocusSettings.h>

namespace rocks {

// 카메라 초점 설정이다(UE FCameraFocusSettings — 37.11.1절). 거리는 cm다.
ROCKS_STRUCT()
struct CameraFocusSettings {
    ROCKS_GENERATED_BODY()

    static constexpr double DefaultManualFocusDistance = 100000.0;
    static constexpr double DefaultFocusSmoothingInterpSpeed = 8.0;

    ROCKS_PROPERTY(Edit, Category = "Focus Method", Help = "How the camera focuses.")
    CameraFocusMethod focusMethod = CameraFocusMethod::Manual;
    ROCKS_PROPERTY(Edit, Category = "Manual Focus Settings",
                   Help = "Focus distance for manual focus, in cm.")
    double manualFocusDistance = DefaultManualFocusDistance;
    ROCKS_PROPERTY(Edit, Category = "Tracking Focus Settings",
                   Help = "Settings for tracking focus.")
    CameraTrackingFocusSettings trackingFocusSettings;
    ROCKS_PROPERTY(Edit, Category = "Focus Settings",
                   Help = "Interpolate focus distance changes instead of jumping.")
    bool smoothFocusChanges = false;
    ROCKS_PROPERTY(Edit, Category = "Focus Settings",
                   Help = "Interpolation speed when smoothing focus changes.")
    double focusSmoothingInterpSpeed = DefaultFocusSmoothingInterpSpeed;
    ROCKS_PROPERTY(Edit, Category = "Focus Settings",
                   Help = "Extra focus distance added to the chosen method, in cm.")
    double focusOffset = 0.0;
};

} // namespace rocks
