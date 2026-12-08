#pragma once

#include <World/Camera/Lens/CameraExposureMethod.h>
#include <World/Camera/Lens/CameraFilmbackSettings.h>
#include <World/Camera/Lens/CameraFocusSettings.h>
#include <World/Camera/Lens/CameraLensSettings.h>
#include <World/Camera/Lens/PlateCropSettings.h>

namespace rocks {

// 렌즈 계산 입력이다(37.11.3절 — 리플렉션 아님). 시네마틱 카메라 Component가 자기 필드로 채운다.
// 기본 노출·초점 거리·조리개는 UE UCineCameraComponent 생성자 값(Enabled·35 mm·f/2.8)이다.
struct CinematicLensSetup {
    static constexpr double DefaultFocalLength = 35.0;
    static constexpr double DefaultAperture = 2.8;

    CameraFilmbackSettings filmback;
    CameraLensSettings lens;
    PlateCropSettings crop;
    CameraFocusSettings focus;
    CameraExposureMethod exposureMethod = CameraExposureMethod::Enabled;
    // mm.
    double focalLength = DefaultFocalLength;
    // f-number.
    double aperture = DefaultAperture;
};

} // namespace rocks
