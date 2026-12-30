#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 안팎 LPF 차단 주파수의 상한이다(Hz — 이 값이면 거르지 않는다).
inline constexpr float MaxInteriorLowPassFrequency = 20000.0f;

// 영역 안팎 설정이다(UE FInteriorSettings — 볼륨 선형, LPF Hz, 시간 s). exterior는 리스너가 안일 때
// 바깥 소리, interior는 리스너가 밖일 때 안쪽 소리에 쓴다(Docs/Design/AudioSystem 3.48.5절
// AU7h2b). 리버브 존의 값이자 WorldSettings::defaultAmbientZone의 형이다(3.63.11절 AU11e).
ROCKS_STRUCT()
struct ZoneInteriorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 1,
                   Help = "Volume of sounds outside the zone heard from inside.")
    float exteriorVolume = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   Help = "Time to fade to the exterior volume.")
    float exteriorTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 20000, Units = "Hertz",
                   DisplayName = "Exterior LPF",
                   Help = "Low pass cutoff for sounds outside the zone heard from inside.")
    float exteriorLowPassFrequency = MaxInteriorLowPassFrequency;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   DisplayName = "Exterior LPFTime",
                   Help = "Time to fade to the exterior low pass cutoff.")
    float exteriorLowPassTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 1,
                   Help = "Volume of sounds inside the zone heard from outside.")
    float interiorVolume = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   Help = "Time to fade to the interior volume.")
    float interiorTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 20000, Units = "Hertz",
                   DisplayName = "Interior LPF",
                   Help = "Low pass cutoff for sounds inside the zone heard from outside.")
    float interiorLowPassFrequency = MaxInteriorLowPassFrequency;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   DisplayName = "Interior LPFTime",
                   Help = "Time to fade to the interior low pass cutoff.")
    float interiorLowPassTime = 0.5f;

    bool operator==(const ZoneInteriorSettings&) const noexcept = default;
};

} // namespace rocks
