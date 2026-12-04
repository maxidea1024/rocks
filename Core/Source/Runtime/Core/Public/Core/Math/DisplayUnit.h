#pragma once

#include <Base/Types.h>

namespace rocks {

// 편집기가 숫자 값을 보이고 받을 때 쓰는 단위다(Docs/Design/EditorMetadata 2.4절 — 리플렉션
// 지정자 ROCKS_PROPERTY(Units = "…")). 저장 값은 늘 필드의 Units 기준이고, 단위는 표시·입력
// 변환에만 쓴다. 목록은 UE 5.8 EUnit(Runtime/Core/Public/Math/UnitConversion.h:19-97)과 같은
// 순서·이름이되 철자 Farenheit를 Fahrenheit로 바로잡았고, UE Unspecified 대신 None(단위 없음)을
// 맨 앞에 둔다. 값은 저장하지 않는다(생성 코드와 메모리에만 있다).
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Units = "Centimeters") double radius = 50.0;
// 이름 변환(DisplayUnitName·ParseDisplayUnit)은 Core/Math/DisplayUnitNames.h다 — 이 헤더는
// 리플렉션 스키마(Meta/EditorMetadata.h)가 include하므로 가볍게 둔다.
enum class DisplayUnit : uint8 {
    None,
    // 길이
    Micrometers,
    Millimeters,
    Centimeters,
    Meters,
    Kilometers,
    Inches,
    Feet,
    Yards,
    Miles,
    Lightyears,
    // 각도
    Degrees,
    Radians,
    // 속도
    CentimetersPerSecond,
    MetersPerSecond,
    KilometersPerHour,
    MilesPerHour,
    // 각속도
    DegreesPerSecond,
    RadiansPerSecond,
    // 가속도
    CentimetersPerSecondSquared,
    MetersPerSecondSquared,
    // 온도
    Celsius,
    Fahrenheit,
    Kelvin,
    // 질량
    Micrograms,
    Milligrams,
    Grams,
    Kilograms,
    MetricTons,
    Ounces,
    Pounds,
    Stones,
    // 밀도
    GramsPerCubicCentimeter,
    GramsPerCubicMeter,
    KilogramsPerCubicCentimeter,
    KilogramsPerCubicMeter,
    // 힘
    Newtons,
    PoundsForce,
    KilogramsForce,
    KilogramCentimetersPerSecondSquared,
    // 토크
    NewtonMeters,
    KilogramCentimetersSquaredPerSecondSquared,
    // 충격량
    NewtonSeconds,
    KilogramCentimeters,
    KilogramMeters,
    // 소리 크기
    Decibels,
    // 진동수
    Hertz,
    Kilohertz,
    Megahertz,
    Gigahertz,
    RevolutionsPerMinute,
    // 데이터 크기
    Bytes,
    Kilobytes,
    Megabytes,
    Gigabytes,
    Terabytes,
    // 광속·광도·조도·휘도·노출
    Lumens,
    Candela,
    Lux,
    CandelaPerMeter2,
    Nit,
    ExposureValue,
    // 시간
    Nanoseconds,
    Microseconds,
    Milliseconds,
    Seconds,
    Minutes,
    Hours,
    Days,
    Months,
    Years,
    // 픽셀 밀도
    PixelsPerInch,
    // 비율·배수
    Percentage,
    Multiplier,
    // 응력
    Pascals,
    KiloPascals,
    MegaPascals,
    GigaPascals,
};

// 마지막 열거자 다음 값이다(표 크기·범위 검사).
inline constexpr uint32 DisplayUnitCount = static_cast<uint32>(DisplayUnit::GigaPascals) + 1;

} // namespace rocks
