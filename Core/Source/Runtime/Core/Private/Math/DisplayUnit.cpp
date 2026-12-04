#include <Core/Math/DisplayUnitNames.h>

namespace rocks {

namespace {

// DisplayUnit 열거자 순서의 이름이다(None 제외 — 첫 원소가 DisplayUnit 값 1).
constexpr StringView UnitNames[] = {
    "Micrometers",
    "Millimeters",
    "Centimeters",
    "Meters",
    "Kilometers",
    "Inches",
    "Feet",
    "Yards",
    "Miles",
    "Lightyears",
    "Degrees",
    "Radians",
    "CentimetersPerSecond",
    "MetersPerSecond",
    "KilometersPerHour",
    "MilesPerHour",
    "DegreesPerSecond",
    "RadiansPerSecond",
    "CentimetersPerSecondSquared",
    "MetersPerSecondSquared",
    "Celsius",
    "Fahrenheit",
    "Kelvin",
    "Micrograms",
    "Milligrams",
    "Grams",
    "Kilograms",
    "MetricTons",
    "Ounces",
    "Pounds",
    "Stones",
    "GramsPerCubicCentimeter",
    "GramsPerCubicMeter",
    "KilogramsPerCubicCentimeter",
    "KilogramsPerCubicMeter",
    "Newtons",
    "PoundsForce",
    "KilogramsForce",
    "KilogramCentimetersPerSecondSquared",
    "NewtonMeters",
    "KilogramCentimetersSquaredPerSecondSquared",
    "NewtonSeconds",
    "KilogramCentimeters",
    "KilogramMeters",
    "Decibels",
    "Hertz",
    "Kilohertz",
    "Megahertz",
    "Gigahertz",
    "RevolutionsPerMinute",
    "Bytes",
    "Kilobytes",
    "Megabytes",
    "Gigabytes",
    "Terabytes",
    "Lumens",
    "Candela",
    "Lux",
    "CandelaPerMeter2",
    "Nit",
    "ExposureValue",
    "Nanoseconds",
    "Microseconds",
    "Milliseconds",
    "Seconds",
    "Minutes",
    "Hours",
    "Days",
    "Months",
    "Years",
    "PixelsPerInch",
    "Percentage",
    "Multiplier",
    "Pascals",
    "KiloPascals",
    "MegaPascals",
    "GigaPascals",
};

static_assert(sizeof(UnitNames) / sizeof(UnitNames[0]) == DisplayUnitCount - 1,
              "DisplayUnit name table must list every unit except None");

} // namespace

StringView DisplayUnitName(DisplayUnit unit) noexcept {
    const uint32 value = static_cast<uint32>(unit);
    if (value == 0) {
        return StringView();
    }

    return value < DisplayUnitCount ? UnitNames[value - 1] : StringView("Unknown");
}

Result<DisplayUnit> ParseDisplayUnit(StringView name) noexcept {
    for (uint32 index = 0; index + 1 < DisplayUnitCount; ++index) {
        if (UnitNames[index] == name) {
            return Result<DisplayUnit>::Success(static_cast<DisplayUnit>(index + 1));
        }
    }

    return Result<DisplayUnit>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
