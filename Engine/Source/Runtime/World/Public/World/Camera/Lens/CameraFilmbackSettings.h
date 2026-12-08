#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 필름백(센서) 크기·오프셋이다(UE FCameraFilmbackSettings — Docs/Design/EngineRuntime 37.11.1절).
// 단위는 mm다. 기본은 Super 35mm 4 Perf(UE 생성자 값)다.
//
// 사용 예:
//   CameraFilmbackSettings filmback;
//   filmback.sensorWidth = 23.76;
//   filmback.sensorHeight = 13.365;
//   const double aspect = filmback.SensorAspectRatio();   // ≈ 1.778
ROCKS_STRUCT()
struct CameraFilmbackSettings {
    ROCKS_GENERATED_BODY()

    static constexpr double DefaultSensorWidth = 24.89;
    static constexpr double DefaultSensorHeight = 18.67;

    ROCKS_PROPERTY(Edit, Category = "Filmback", Min = 0.001,
                   Help = "Horizontal size of the filmback or digital sensor, in mm.")
    double sensorWidth = DefaultSensorWidth;
    ROCKS_PROPERTY(Edit, Category = "Filmback", Min = 0.001,
                   Help = "Vertical size of the filmback or digital sensor, in mm.")
    double sensorHeight = DefaultSensorHeight;
    ROCKS_PROPERTY(Edit, Category = "Filmback", Help = "Horizontal offset of the filmback, in mm.")
    double sensorHorizontalOffset = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Filmback", Help = "Vertical offset of the filmback, in mm.")
    double sensorVerticalOffset = 0.0;

    // 폭 / 높이다(높이가 0 이하면 0 — UE RecalcSensorAspectRatio, 저장하지 않는다).
    double SensorAspectRatio() const noexcept {
        return sensorHeight > 0.0 ? sensorWidth / sensorHeight : 0.0;
    }

    // 네 필드가 모두 같은지다(UE operator== — 프리셋 이름 찾기).
    friend bool operator==(const CameraFilmbackSettings& left,
                           const CameraFilmbackSettings& right) noexcept {
        return left.sensorWidth == right.sensorWidth && left.sensorHeight == right.sensorHeight &&
               left.sensorHorizontalOffset == right.sensorHorizontalOffset &&
               left.sensorVerticalOffset == right.sensorVerticalOffset;
    }
};

} // namespace rocks
