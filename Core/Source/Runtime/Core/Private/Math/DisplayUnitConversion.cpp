#include <Core/Math/DisplayUnitConversion.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/UnitConversion.h>
#include <Core/Text/NumberText.h>

// 표시 단위 환산·선택·입력 식이다(Docs/Design/EditorMetadata 2.4절 — UE UnitConversion.cpp 대응).
namespace rocks {

namespace {

// DisplayUnit 값 1부터의 종류다(UE UnitTypes와 같은 순서 — UnitConversion.cpp
// DisplayUnitTypeTable).
constexpr DisplayUnitType DisplayUnitTypeTable[] = {
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Distance,
    DisplayUnitType::Angle,
    DisplayUnitType::Angle,
    DisplayUnitType::Speed,
    DisplayUnitType::Speed,
    DisplayUnitType::Speed,
    DisplayUnitType::Speed,
    DisplayUnitType::AngularSpeed,
    DisplayUnitType::AngularSpeed,
    DisplayUnitType::Acceleration,
    DisplayUnitType::Acceleration,
    DisplayUnitType::Temperature,
    DisplayUnitType::Temperature,
    DisplayUnitType::Temperature,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Mass,
    DisplayUnitType::Density,
    DisplayUnitType::Density,
    DisplayUnitType::Density,
    DisplayUnitType::Density,
    DisplayUnitType::Force,
    DisplayUnitType::Force,
    DisplayUnitType::Force,
    DisplayUnitType::Force,
    DisplayUnitType::Torque,
    DisplayUnitType::Torque,
    DisplayUnitType::Impulse,
    DisplayUnitType::PositionalImpulse,
    DisplayUnitType::PositionalImpulse,
    DisplayUnitType::Loudness,
    DisplayUnitType::Frequency,
    DisplayUnitType::Frequency,
    DisplayUnitType::Frequency,
    DisplayUnitType::Frequency,
    DisplayUnitType::Frequency,
    DisplayUnitType::DataSize,
    DisplayUnitType::DataSize,
    DisplayUnitType::DataSize,
    DisplayUnitType::DataSize,
    DisplayUnitType::DataSize,
    DisplayUnitType::LuminousFlux,
    DisplayUnitType::LuminousIntensity,
    DisplayUnitType::Illuminance,
    DisplayUnitType::Luminance,
    DisplayUnitType::Luminance,
    DisplayUnitType::ExposureValue,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::Time,
    DisplayUnitType::PixelDensity,
    DisplayUnitType::Multipliers,
    DisplayUnitType::Multipliers,
    DisplayUnitType::Stress,
    DisplayUnitType::Stress,
    DisplayUnitType::Stress,
    DisplayUnitType::Stress,
};

// DisplayUnit 값 1부터의 표시 약어다(UE DisplayStrings — UTF-8).
constexpr StringView DisplayUnitSymbolTable[] = {
    "\xC2\xB5m",
    "mm",
    "cm",
    "m",
    "km",
    "in",
    "ft",
    "yd",
    "mi",
    "ly",
    "\xC2\xB0",
    "rad",
    "cm/s",
    "m/s",
    "km/h",
    "mi/h",
    "deg/s",
    "rad/s",
    "cm/s\xC2\xB2",
    "m/s\xC2\xB2",
    "\xC2\xB0"
    "C",
    "\xC2\xB0"
    "F",
    "K",
    "\xC2\xB5g",
    "mg",
    "g",
    "kg",
    "t",
    "oz",
    "lb",
    "st",
    "g/cm\xC2\xB3",
    "g/m\xC2\xB3",
    "kg/cm\xC2\xB3",
    "kg/m\xC2\xB3",
    "N",
    "lbf",
    "kgf",
    "kgcm/s\xC2\xB2",
    "Nm",
    "kgcm\xC2\xB2/s\xC2\xB2",
    "Ns",
    "kgcm",
    "kgm",
    "dB",
    "Hz",
    "KHz",
    "MHz",
    "GHz",
    "rpm",
    "B",
    "KiB",
    "MiB",
    "GiB",
    "TiB",
    "lm",
    "cd",
    "lux",
    "cd/m2",
    "nt",
    "EV",
    "ns",
    "\xC2\xB5s",
    "ms",
    "s",
    "min",
    "hr",
    "dy",
    "mth",
    "yr",
    "ppi",
    "%",
    "x",
    "Pa",
    "kPa",
    "MPa",
    "GPa",
};

constexpr usize DisplayUnitTableCount =
    sizeof(DisplayUnitTypeTable) / sizeof(DisplayUnitTypeTable[0]);
static_assert(DisplayUnitTableCount == static_cast<usize>(DisplayUnit::GigaPascals),
              "DisplayUnit table must match the enum");
static_assert(DisplayUnitTypeCount == static_cast<usize>(DisplayUnitType::Stress),
              "DisplayUnitTypeCount must match the enum");
static_assert(sizeof(DisplayUnitSymbolTable) / sizeof(DisplayUnitSymbolTable[0]) ==
                  DisplayUnitTableCount,
              "DisplayUnit symbol table must match the enum");

// 입력 단위 후보다(UE ParseCandidates — 대소문자 무시 가장 긴 일치. Rocks 정규 철자 Fahrenheit도
// 받는다).
struct DisplayUnitCandidate {
    StringView text;
    DisplayUnit unit;
};

constexpr DisplayUnitCandidate DisplayUnitCandidates[] = {
    {"Micrometers", DisplayUnit::Micrometers},
    {"um", DisplayUnit::Micrometers},
    {"\xC2\xB5m", DisplayUnit::Micrometers},
    {"Millimeters", DisplayUnit::Millimeters},
    {"mm", DisplayUnit::Millimeters},
    {"Centimeters", DisplayUnit::Centimeters},
    {"cm", DisplayUnit::Centimeters},
    {"Meters", DisplayUnit::Meters},
    {"m", DisplayUnit::Meters},
    {"Kilometers", DisplayUnit::Kilometers},
    {"km", DisplayUnit::Kilometers},
    {"Inches", DisplayUnit::Inches},
    {"in", DisplayUnit::Inches},
    {"Feet", DisplayUnit::Feet},
    {"ft", DisplayUnit::Feet},
    {"Yards", DisplayUnit::Yards},
    {"yd", DisplayUnit::Yards},
    {"Miles", DisplayUnit::Miles},
    {"mi", DisplayUnit::Miles},
    {"Lightyears", DisplayUnit::Lightyears},
    {"ly", DisplayUnit::Lightyears},
    {"Degrees", DisplayUnit::Degrees},
    {"deg", DisplayUnit::Degrees},
    {"\xC2\xB0", DisplayUnit::Degrees},
    {"Radians", DisplayUnit::Radians},
    {"rad", DisplayUnit::Radians},
    {"CentimetersPerSecond", DisplayUnit::CentimetersPerSecond},
    {"cm/s", DisplayUnit::CentimetersPerSecond},
    {"MetersPerSecond", DisplayUnit::MetersPerSecond},
    {"m/s", DisplayUnit::MetersPerSecond},
    {"KilometersPerHour", DisplayUnit::KilometersPerHour},
    {"km/h", DisplayUnit::KilometersPerHour},
    {"kmph", DisplayUnit::KilometersPerHour},
    {"MilesPerHour", DisplayUnit::MilesPerHour},
    {"mi/h", DisplayUnit::MilesPerHour},
    {"mph", DisplayUnit::MilesPerHour},
    {"DegreesPerSecond", DisplayUnit::DegreesPerSecond},
    {"deg/s", DisplayUnit::DegreesPerSecond},
    {"RadiansPerSecond", DisplayUnit::RadiansPerSecond},
    {"rad/s", DisplayUnit::RadiansPerSecond},
    {"CentimetersPerSecondSquared", DisplayUnit::CentimetersPerSecondSquared},
    {"cm/s2", DisplayUnit::CentimetersPerSecondSquared},
    {"cm/s\xC2\xB2", DisplayUnit::CentimetersPerSecondSquared},
    {"cm/s^2", DisplayUnit::CentimetersPerSecondSquared},
    {"MetersPerSecondSquared", DisplayUnit::MetersPerSecondSquared},
    {"m/s2", DisplayUnit::MetersPerSecondSquared},
    {"m/s\xC2\xB2", DisplayUnit::MetersPerSecondSquared},
    {"m/s^2", DisplayUnit::MetersPerSecondSquared},
    {"Celsius", DisplayUnit::Celsius},
    {"C", DisplayUnit::Celsius},
    {"degC", DisplayUnit::Celsius},
    {"\xC2\xB0"
     "C",
     DisplayUnit::Celsius},
    {"Fahrenheit", DisplayUnit::Fahrenheit},
    {"Farenheit", DisplayUnit::Fahrenheit},
    {"F", DisplayUnit::Fahrenheit},
    {"degF", DisplayUnit::Fahrenheit},
    {"\xC2\xB0"
     "F",
     DisplayUnit::Fahrenheit},
    {"Kelvin", DisplayUnit::Kelvin},
    {"K", DisplayUnit::Kelvin},
    {"Micrograms", DisplayUnit::Micrograms},
    {"ug", DisplayUnit::Micrograms},
    {"\xC2\xB5g", DisplayUnit::Micrograms},
    {"Milligrams", DisplayUnit::Milligrams},
    {"mg", DisplayUnit::Milligrams},
    {"Grams", DisplayUnit::Grams},
    {"g", DisplayUnit::Grams},
    {"Kilograms", DisplayUnit::Kilograms},
    {"kg", DisplayUnit::Kilograms},
    {"MetricTons", DisplayUnit::MetricTons},
    {"t", DisplayUnit::MetricTons},
    {"Ounces", DisplayUnit::Ounces},
    {"oz", DisplayUnit::Ounces},
    {"Pounds", DisplayUnit::Pounds},
    {"lb", DisplayUnit::Pounds},
    {"Stones", DisplayUnit::Stones},
    {"st", DisplayUnit::Stones},
    {"GramsPerCubicCentimeter", DisplayUnit::GramsPerCubicCentimeter},
    {"g/cm3", DisplayUnit::GramsPerCubicCentimeter},
    {"g/cm\xC2\xB3", DisplayUnit::GramsPerCubicCentimeter},
    {"GramsPerCubicMeter", DisplayUnit::GramsPerCubicMeter},
    {"g/m3", DisplayUnit::GramsPerCubicMeter},
    {"g/m\xC2\xB3", DisplayUnit::GramsPerCubicMeter},
    {"KilogramsPerCubicCentimeter", DisplayUnit::KilogramsPerCubicCentimeter},
    {"kg/cm3", DisplayUnit::KilogramsPerCubicCentimeter},
    {"kg/cm\xC2\xB3", DisplayUnit::KilogramsPerCubicCentimeter},
    {"KilogramsPerCubicMeter", DisplayUnit::KilogramsPerCubicMeter},
    {"kg/m3", DisplayUnit::KilogramsPerCubicMeter},
    {"kg/m\xC2\xB3", DisplayUnit::KilogramsPerCubicMeter},
    {"Newtons", DisplayUnit::Newtons},
    {"N", DisplayUnit::Newtons},
    {"PoundsForce", DisplayUnit::PoundsForce},
    {"lbf", DisplayUnit::PoundsForce},
    {"KilogramsForce", DisplayUnit::KilogramsForce},
    {"kgf", DisplayUnit::KilogramsForce},
    {"KilogramsCentimetersPerSecondSquared", DisplayUnit::KilogramCentimetersPerSecondSquared},
    {"kgcm/s2", DisplayUnit::KilogramCentimetersPerSecondSquared},
    {"kgcm/s\xC2\xB2", DisplayUnit::KilogramCentimetersPerSecondSquared},
    {"NewtonMeters", DisplayUnit::NewtonMeters},
    {"Nm", DisplayUnit::NewtonMeters},
    {"KilogramsCentimetersSquaredPerSecondSquared",
     DisplayUnit::KilogramCentimetersSquaredPerSecondSquared},
    {"kgcm2/s2", DisplayUnit::KilogramCentimetersSquaredPerSecondSquared},
    {"kgcm\xC2\xB2/s\xC2\xB2", DisplayUnit::KilogramCentimetersSquaredPerSecondSquared},
    {"NewtonSeconds", DisplayUnit::NewtonSeconds},
    {"Ns", DisplayUnit::NewtonSeconds},
    {"KilogramCentimeters", DisplayUnit::KilogramCentimeters},
    {"kgcm", DisplayUnit::KilogramCentimeters},
    {"KilogramMeters", DisplayUnit::KilogramMeters},
    {"kgm", DisplayUnit::KilogramMeters},
    {"Decibels", DisplayUnit::Decibels},
    {"dB", DisplayUnit::Decibels},
    {"Hertz", DisplayUnit::Hertz},
    {"Hz", DisplayUnit::Hertz},
    {"Kilohertz", DisplayUnit::Kilohertz},
    {"KHz", DisplayUnit::Kilohertz},
    {"Megahertz", DisplayUnit::Megahertz},
    {"MHz", DisplayUnit::Megahertz},
    {"Gigahertz", DisplayUnit::Gigahertz},
    {"GHz", DisplayUnit::Gigahertz},
    {"RevolutionsPerMinute", DisplayUnit::RevolutionsPerMinute},
    {"rpm", DisplayUnit::RevolutionsPerMinute},
    {"Bytes", DisplayUnit::Bytes},
    {"B", DisplayUnit::Bytes},
    {"Kilobytes", DisplayUnit::Kilobytes},
    {"KB", DisplayUnit::Kilobytes},
    {"KiB", DisplayUnit::Kilobytes},
    {"Megabytes", DisplayUnit::Megabytes},
    {"MB", DisplayUnit::Megabytes},
    {"MiB", DisplayUnit::Megabytes},
    {"Gigabytes", DisplayUnit::Gigabytes},
    {"GB", DisplayUnit::Gigabytes},
    {"GiB", DisplayUnit::Gigabytes},
    {"Terabytes", DisplayUnit::Terabytes},
    {"TB", DisplayUnit::Terabytes},
    {"TiB", DisplayUnit::Terabytes},
    {"Lumens", DisplayUnit::Lumens},
    {"lm", DisplayUnit::Lumens},
    {"Candela", DisplayUnit::Candela},
    {"cd", DisplayUnit::Candela},
    {"Lux", DisplayUnit::Lux},
    {"lx", DisplayUnit::Lux},
    {"CandelaPerMeterSquared", DisplayUnit::CandelaPerMeter2},
    {"cd/m2", DisplayUnit::CandelaPerMeter2},
    {"CandelaPerMeter2", DisplayUnit::CandelaPerMeter2},
    {"Nits", DisplayUnit::Nit},
    {"nt", DisplayUnit::Nit},
    {"EV", DisplayUnit::ExposureValue},
    {"Nanoseconds", DisplayUnit::Nanoseconds},
    {"ns", DisplayUnit::Nanoseconds},
    {"Microseconds", DisplayUnit::Microseconds},
    {"us", DisplayUnit::Microseconds},
    {"\xC2\xB5s", DisplayUnit::Microseconds},
    {"Milliseconds", DisplayUnit::Milliseconds},
    {"ms", DisplayUnit::Milliseconds},
    {"Seconds", DisplayUnit::Seconds},
    {"s", DisplayUnit::Seconds},
    {"Minutes", DisplayUnit::Minutes},
    {"min", DisplayUnit::Minutes},
    {"Hours", DisplayUnit::Hours},
    {"hrs", DisplayUnit::Hours},
    // 표시 약어 hr도 받는다(UE 후보표에는 hrs뿐이라 보인 값을 다시 커밋하면 실패한다).
    {"hr", DisplayUnit::Hours},
    {"Days", DisplayUnit::Days},
    {"dy", DisplayUnit::Days},
    {"Months", DisplayUnit::Months},
    {"mth", DisplayUnit::Months},
    {"Years", DisplayUnit::Years},
    {"yr", DisplayUnit::Years},
    {"ppi", DisplayUnit::PixelsPerInch},
    {"dpi", DisplayUnit::PixelsPerInch},
    {"Percent", DisplayUnit::Percentage},
    {"%", DisplayUnit::Percentage},
    {"Times", DisplayUnit::Multiplier},
    {"x", DisplayUnit::Multiplier},
    {"Multiplier", DisplayUnit::Multiplier},
    {"Pascals", DisplayUnit::Pascals},
    {"Pa", DisplayUnit::Pascals},
    {"KiloPascals", DisplayUnit::KiloPascals},
    {"kPa", DisplayUnit::KiloPascals},
    {"MegaPascals", DisplayUnit::MegaPascals},
    {"MPa", DisplayUnit::MegaPascals},
    {"GigaPascals", DisplayUnit::GigaPascals},
    {"GPa", DisplayUnit::GigaPascals},
};

bool IsDisplayUnitValue(DisplayUnit unit) noexcept {
    return static_cast<usize>(unit) >= 1 && static_cast<usize>(unit) <= DisplayUnitTableCount;
}

// 종류마다 통일 단위로 가는 계수다(UE *DisplayUnificationFactor — 길이 m, 각도 도, 속도 km/h,
// 각속도 도/s, 가속도 m/s², 질량 g, 밀도 g/cm³, 힘 N, 토크 N·m, 위치 임펄스 kg·m, 주파수 kHz,
// 데이터 MB, 시간 시, 배수 1, 응력 Pa).
double DisplayDistanceFactor(DisplayUnit unit) noexcept {
    // 1 in = 1/39.3700787 m(UE 계수 그대로), 그 위로 12·3·1760배.
    constexpr double InchMeters = 1.0 / 39.3700787;
    switch (unit) {
    case DisplayUnit::Micrometers:
        return 0.000001;
    case DisplayUnit::Millimeters:
        return 0.001;
    case DisplayUnit::Centimeters:
        return 1.0 / math::CentimetersPerMeter<double>;
    case DisplayUnit::Kilometers:
        return 1000.0;
    case DisplayUnit::Lightyears:
        return 9.4605284e15;
    case DisplayUnit::Miles:
        return 1760.0 * 3.0 * 12.0 * InchMeters;
    case DisplayUnit::Yards:
        return 3.0 * 12.0 * InchMeters;
    case DisplayUnit::Feet:
        return 12.0 * InchMeters;
    case DisplayUnit::Inches:
        return InchMeters;
    default:
        return 1.0;
    }
}

double DisplayTypeFactor(DisplayUnit unit) noexcept {
    switch (unit) {
    case DisplayUnit::Radians:
        return 180.0 / math::Pi<double>;
    case DisplayUnit::CentimetersPerSecond:
        return 0.036;
    case DisplayUnit::MetersPerSecond:
        return 3.6;
    case DisplayUnit::MilesPerHour:
        return DisplayDistanceFactor(DisplayUnit::Miles) / 1000.0;
    case DisplayUnit::RadiansPerSecond:
        return 180.0 / math::Pi<double>;
    // UE는 float 0.01f(오차 있음)다 — 정확한 0.01을 쓴다(2.4절).
    case DisplayUnit::CentimetersPerSecondSquared:
        return 1.0 / math::CentimetersPerMeter<double>;
    case DisplayUnit::Micrograms:
        return 0.000001;
    case DisplayUnit::Milligrams:
        return 0.001;
    case DisplayUnit::Kilograms:
        return 1000.0;
    case DisplayUnit::MetricTons:
        return 1000000.0;
    case DisplayUnit::Ounces:
        return 28.3495;
    case DisplayUnit::Pounds:
        return 16.0 * 28.3495;
    case DisplayUnit::Stones:
        return 14.0 * 16.0 * 28.3495;
    case DisplayUnit::GramsPerCubicMeter:
        return 0.000001;
    case DisplayUnit::KilogramsPerCubicCentimeter:
        return 1000.0;
    case DisplayUnit::KilogramsPerCubicMeter:
        return 1.0 / math::KilogramsPerCubicMeterPerGramPerCubicCentimeter<double>;
    case DisplayUnit::PoundsForce:
        return 4.44822162;
    case DisplayUnit::KilogramsForce:
        return 9.80665;
    case DisplayUnit::KilogramCentimetersPerSecondSquared:
        return 1.0 / math::CentimetersPerMeter<double>;
    case DisplayUnit::KilogramCentimetersSquaredPerSecondSquared:
        return 1.0 / math::SquareCentimetersPerSquareMeter<double>;
    case DisplayUnit::KilogramCentimeters:
        return 1.0 / math::CentimetersPerMeter<double>;
    case DisplayUnit::Hertz:
        return 0.001;
    case DisplayUnit::Megahertz:
        return 1000.0;
    case DisplayUnit::Gigahertz:
        return 1000000.0;
    case DisplayUnit::RevolutionsPerMinute:
        return 0.001 / 60.0;
    case DisplayUnit::Bytes:
        return 1.0 / (1024.0 * 1024.0);
    case DisplayUnit::Kilobytes:
        return 1.0 / 1024.0;
    case DisplayUnit::Gigabytes:
        return 1024.0;
    case DisplayUnit::Terabytes:
        return 1024.0 * 1024.0;
    case DisplayUnit::Nanoseconds:
        return 1.0 / (1000.0 * 1000.0 * 1000.0 * 60.0 * 60.0);
    case DisplayUnit::Microseconds:
        return 1.0 / (1000.0 * 1000.0 * 60.0 * 60.0);
    case DisplayUnit::Milliseconds:
        return 1.0 / (1000.0 * 60.0 * 60.0);
    case DisplayUnit::Seconds:
        return 1.0 / (60.0 * 60.0);
    case DisplayUnit::Minutes:
        return 1.0 / 60.0;
    case DisplayUnit::Days:
        return 24.0;
    case DisplayUnit::Months:
        return (365.242 * 24.0) / 12.0;
    case DisplayUnit::Years:
        return 365.242 * 24.0;
    case DisplayUnit::Percentage:
        return 0.01;
    case DisplayUnit::KiloPascals:
        return 1000.0;
    case DisplayUnit::MegaPascals:
        return 1000000.0;
    case DisplayUnit::GigaPascals:
        return 1000000000.0;
    default:
        return 1.0;
    }
}

double DisplayUnificationFactor(DisplayUnit unit) noexcept {
    return DisplayUnitTypeOf(unit) == DisplayUnitType::Distance ? DisplayDistanceFactor(unit)
                                                                : DisplayTypeFactor(unit);
}

// 크기 맞춤 계열이다(UE GetQuantizationBounds — 단위와 다음 단위로 가는 배수, 0은 끝).
struct DisplayQuantum {
    DisplayUnit unit;
    double factor;
};

constexpr DisplayQuantum QuantaMetricDistance[] = {{DisplayUnit::Micrometers, 1000.0},
                                                   {DisplayUnit::Millimeters, 10.0},
                                                   {DisplayUnit::Centimeters, 100.0},
                                                   {DisplayUnit::Meters, 1000.0},
                                                   {DisplayUnit::Kilometers, 0.0}};
constexpr DisplayQuantum QuantaImperialDistance[] = {{DisplayUnit::Inches, 12.0},
                                                     {DisplayUnit::Feet, 3.0},
                                                     {DisplayUnit::Yards, 1760.0},
                                                     {DisplayUnit::Miles, 0.0}};
constexpr DisplayQuantum QuantaMetricMass[] = {{DisplayUnit::Micrograms, 1000.0},
                                               {DisplayUnit::Milligrams, 1000.0},
                                               {DisplayUnit::Grams, 1000.0},
                                               {DisplayUnit::Kilograms, 1000.0},
                                               {DisplayUnit::MetricTons, 0.0}};
constexpr DisplayQuantum QuantaImperialMass[] = {
    {DisplayUnit::Ounces, 16.0}, {DisplayUnit::Pounds, 14.0}, {DisplayUnit::Stones, 0.0}};
// 밀도는 크기 순 사슬이다(g/m³ → kg/m³ → g/cm³ → kg/cm³, 1000배씩). UE 표는 열거 순서에 0.000001을
// 섞어 값이 틀린 단위로 간다(2 g/cm³ → 2e9 kg/m³ — 2.4절).
constexpr DisplayQuantum QuantaMetricDensity[] = {{DisplayUnit::GramsPerCubicMeter, 1000.0},
                                                  {DisplayUnit::KilogramsPerCubicMeter, 1000.0},
                                                  {DisplayUnit::GramsPerCubicCentimeter, 1000.0},
                                                  {DisplayUnit::KilogramsPerCubicCentimeter, 0.0}};
constexpr DisplayQuantum QuantaFrequency[] = {{DisplayUnit::Hertz, 1000.0},
                                              {DisplayUnit::Kilohertz, 1000.0},
                                              {DisplayUnit::Megahertz, 1000.0},
                                              {DisplayUnit::Gigahertz, 0.0}};
constexpr DisplayQuantum QuantaDataSize[] = {{DisplayUnit::Bytes, 1024.0},
                                             {DisplayUnit::Kilobytes, 1024.0},
                                             {DisplayUnit::Megabytes, 1024.0},
                                             {DisplayUnit::Gigabytes, 1024.0},
                                             {DisplayUnit::Terabytes, 0.0}};
constexpr DisplayQuantum QuantaTime[] = {
    {DisplayUnit::Microseconds, 1000.0}, {DisplayUnit::Milliseconds, 1000.0},
    {DisplayUnit::Seconds, 60.0},        {DisplayUnit::Minutes, 60.0},
    {DisplayUnit::Hours, 24.0},          {DisplayUnit::Days, 365.242 / 12.0},
    {DisplayUnit::Months, 12.0},         {DisplayUnit::Years, 0.0}};
constexpr DisplayQuantum QuantaStress[] = {{DisplayUnit::Pascals, 1000.0},
                                           {DisplayUnit::KiloPascals, 1000.0},
                                           {DisplayUnit::MegaPascals, 1000.0},
                                           {DisplayUnit::GigaPascals, 0.0}};

struct DisplayQuantumList {
    const DisplayQuantum* items;
    usize count;
};

template <usize Count>
constexpr DisplayQuantumList DisplayQuantaOf(const DisplayQuantum (&items)[Count]) noexcept {
    return {items, Count};
}

DisplayQuantumList DisplayQuantaFor(DisplayUnit unit) noexcept {
    switch (unit) {
    case DisplayUnit::Micrometers:
    case DisplayUnit::Millimeters:
    case DisplayUnit::Centimeters:
    case DisplayUnit::Meters:
    case DisplayUnit::Kilometers:
        return DisplayQuantaOf(QuantaMetricDistance);
    case DisplayUnit::Inches:
    case DisplayUnit::Feet:
    case DisplayUnit::Yards:
    case DisplayUnit::Miles:
        return DisplayQuantaOf(QuantaImperialDistance);
    case DisplayUnit::Micrograms:
    case DisplayUnit::Milligrams:
    case DisplayUnit::Grams:
    case DisplayUnit::Kilograms:
    case DisplayUnit::MetricTons:
        return DisplayQuantaOf(QuantaMetricMass);
    case DisplayUnit::Ounces:
    case DisplayUnit::Pounds:
    case DisplayUnit::Stones:
        return DisplayQuantaOf(QuantaImperialMass);
    case DisplayUnit::GramsPerCubicCentimeter:
    case DisplayUnit::GramsPerCubicMeter:
    case DisplayUnit::KilogramsPerCubicCentimeter:
    case DisplayUnit::KilogramsPerCubicMeter:
        return DisplayQuantaOf(QuantaMetricDensity);
    case DisplayUnit::Hertz:
    case DisplayUnit::Kilohertz:
    case DisplayUnit::Megahertz:
    case DisplayUnit::Gigahertz:
        return DisplayQuantaOf(QuantaFrequency);
    case DisplayUnit::Bytes:
    case DisplayUnit::Kilobytes:
    case DisplayUnit::Megabytes:
    case DisplayUnit::Gigabytes:
    case DisplayUnit::Terabytes:
        return DisplayQuantaOf(QuantaDataSize);
    case DisplayUnit::Microseconds:
    case DisplayUnit::Milliseconds:
    case DisplayUnit::Seconds:
    case DisplayUnit::Minutes:
    case DisplayUnit::Hours:
    case DisplayUnit::Days:
    case DisplayUnit::Months:
    case DisplayUnit::Years:
        return DisplayQuantaOf(QuantaTime);
    case DisplayUnit::Pascals:
    case DisplayUnit::KiloPascals:
    case DisplayUnit::MegaPascals:
    case DisplayUnit::GigaPascals:
        return DisplayQuantaOf(QuantaStress);
    default:
        return {nullptr, 0};
    }
}

double DisplayAbsolute(double value) noexcept {
    return value < 0.0 ? -value : value;
}

// ---- 입력 식 ----

enum class UnitTokenKind : uint8 {
    Number,
    Plus,
    Minus,
    Star,
    Slash,
    Open,
    Close,
    PlusAssign,
    MinusAssign,
    StarAssign,
    SlashAssign,
    End,
};

struct UnitToken {
    UnitTokenKind kind = UnitTokenKind::End;
    DisplayUnitValue number{};
};

char UnitLowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// text[at..]가 candidate로 시작하는지다(ASCII 대소문자 무시, 그 밖의 byte는 그대로).
bool UnitStartsWith(StringView text, usize at, StringView candidate) noexcept {
    if (at + candidate.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < candidate.ByteCount(); ++index) {
        if (UnitLowerAscii(text.Data()[at + index]) != UnitLowerAscii(candidate.Data()[index])) {
            return false;
        }
    }

    return true;
}

bool UnitIsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool UnitIsSpace(char c) noexcept {
    return c == ' ' || c == '\t';
}

class UnitExpressionLexer {
public:
    explicit UnitExpressionLexer(StringView text) noexcept : text_(text) {
    }

    Result<UnitToken> Next() noexcept {
        SkipSpace();
        if (at_ == text_.ByteCount()) {
            return Result<UnitToken>::Success(UnitToken{});
        }

        const char c = text_.Data()[at_];
        const bool assign = at_ + 1 < text_.ByteCount() && text_.Data()[at_ + 1] == '=';
        const auto symbol = [&](UnitTokenKind plain, UnitTokenKind compound) noexcept {
            UnitToken token;
            token.kind = assign ? compound : plain;
            at_ += assign ? 2 : 1;
            return Result<UnitToken>::Success(token);
        };
        switch (c) {
        case '+':
            return symbol(UnitTokenKind::Plus, UnitTokenKind::PlusAssign);
        case '-':
            return symbol(UnitTokenKind::Minus, UnitTokenKind::MinusAssign);
        case '*':
            return symbol(UnitTokenKind::Star, UnitTokenKind::StarAssign);
        case '/':
            return symbol(UnitTokenKind::Slash, UnitTokenKind::SlashAssign);
        case '(': {
            ++at_;
            UnitToken token;
            token.kind = UnitTokenKind::Open;
            return Result<UnitToken>::Success(token);
        }
        case ')': {
            ++at_;
            UnitToken token;
            token.kind = UnitTokenKind::Close;
            return Result<UnitToken>::Success(token);
        }
        default:
            return NumberToken();
        }
    }

private:
    void SkipSpace() noexcept {
        while (at_ < text_.ByteCount() && UnitIsSpace(text_.Data()[at_])) {
            ++at_;
        }
    }

    // 숫자(정수부·소수부 — 지수 없음) 뒤 공백 허용 단위 약어다(UE ConsumeNumberWithUnits).
    Result<UnitToken> NumberToken() noexcept {
        const char* data = text_.Data();
        const usize start = at_;
        usize digits = 0;
        while (at_ < text_.ByteCount() && UnitIsDigit(data[at_])) {
            ++at_;
            ++digits;
        }

        if (at_ < text_.ByteCount() && data[at_] == '.') {
            ++at_;
            while (at_ < text_.ByteCount() && UnitIsDigit(data[at_])) {
                ++at_;
                ++digits;
            }
        }

        if (digits == 0) {
            at_ = start;
            return Result<UnitToken>::Failure(ErrorCode::InvalidArgument);
        }

        // 숫자 범위는 공용 파서로 읽는다(가장 가까운 값 반올림 — "0.3"이 0.3, 너무 크면 Overflow).
        auto parsed = TryParseDouble(StringView(data + start, at_ - start));
        if (!parsed) {
            return Result<UnitToken>::Failure(parsed.Error());
        }

        UnitToken token;
        token.kind = UnitTokenKind::Number;
        token.number.value = parsed.Value();
        const usize afterNumber = at_;
        SkipSpace();
        // 가장 긴 대소문자 무시 일치, 길이가 같으면 대소문자까지 맞는 후보다("ns" 나노초와 "Ns"
        // 뉴턴초 — UE는 표에서 먼저 나온 것이라 "1ns"가 뉴턴초가 된다).
        usize longest = 0;
        bool exact = false;
        for (const DisplayUnitCandidate& candidate : DisplayUnitCandidates) {
            if (!UnitStartsWith(text_, at_, candidate.text)) {
                continue;
            }

            const bool candidateExact =
                StringView(data + at_, candidate.text.ByteCount()) == candidate.text;
            if (candidate.text.ByteCount() > longest ||
                (candidate.text.ByteCount() == longest && candidateExact && !exact)) {
                longest = candidate.text.ByteCount();
                exact = candidateExact;
                token.number.unit = candidate.unit;
            }
        }

        at_ = longest != 0 ? at_ + longest : afterNumber;
        return Result<UnitToken>::Success(token);
    }

    StringView text_;
    usize at_ = 0;
};

// 재귀 하강 평가기다(UE 문법: 단항 + -, 이항 * / 가 + - 보다 먼저, 괄호).
// 괄호·단항 중첩 상한이다(재귀 하강이라 붙여넣은 긴 입력이 스택을 넘지 않게 — 넘으면
// InvalidArgument).
inline constexpr usize MaxUnitExpressionDepth = 64;

class UnitExpressionEvaluator {
public:
    UnitExpressionEvaluator(StringView text, DisplayUnit inputUnit) noexcept
        : lexer_(text), inputUnit_(inputUnit) {
    }

    Result<void> Start() noexcept {
        return Advance();
    }

    const UnitToken& Current() const noexcept {
        return current_;
    }

    Result<void> Advance() noexcept {
        auto next = lexer_.Next();
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        current_ = next.Value();
        return Result<void>::Success();
    }

    Result<DisplayUnitValue> Expression() noexcept {
        auto left = Term();
        if (!left) {
            return left;
        }

        DisplayUnitValue value = left.Value();
        while (current_.kind == UnitTokenKind::Plus || current_.kind == UnitTokenKind::Minus) {
            const bool add = current_.kind == UnitTokenKind::Plus;
            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            auto right = Term();
            if (!right) {
                return right;
            }

            auto combined = AddOrSubtract(value, right.Value(), add);
            if (!combined) {
                return combined;
            }

            value = combined.Value();
        }

        return Result<DisplayUnitValue>::Success(value);
    }

    // a + b·a - b다(UE: 한쪽만 단위가 있으면 다른 쪽은 입력 단위, 왼쪽 단위로 맞춘다).
    Result<DisplayUnitValue> AddOrSubtract(DisplayUnitValue a, DisplayUnitValue b,
                                           bool add) const noexcept {
        DisplayUnit left = a.unit;
        DisplayUnit right = b.unit;
        if (left == DisplayUnit::None && right != DisplayUnit::None) {
            left = inputUnit_;
        } else if (left != DisplayUnit::None && right == DisplayUnit::None) {
            right = inputUnit_;
        }

        if (!AreDisplayUnitsCompatible(left, right)) {
            return Result<DisplayUnitValue>::Failure(ErrorCode::TypeMismatch);
        }

        DisplayUnitValue result;
        if (left != DisplayUnit::None) {
            auto converted = ConvertDisplayUnit(b.value, right, left);
            if (!converted) {
                return Result<DisplayUnitValue>::Failure(converted.Error());
            }

            result.value = add ? a.value + converted.Value() : a.value - converted.Value();
            result.unit = left;
        } else {
            auto converted = ConvertDisplayUnit(a.value, left, right);
            if (!converted) {
                return Result<DisplayUnitValue>::Failure(converted.Error());
            }

            result.value = add ? converted.Value() + b.value : converted.Value() - b.value;
            result.unit = right;
        }

        return Result<DisplayUnitValue>::Success(result);
    }

    // a * b·a / b다(UE: 단위끼리 곱하기·단위로 나누기·0으로 나누기는 오류).
    static Result<DisplayUnitValue> MultiplyOrDivide(DisplayUnitValue a, DisplayUnitValue b,
                                                     bool multiply) noexcept {
        DisplayUnitValue result;
        if (multiply) {
            if (a.unit != DisplayUnit::None && b.unit != DisplayUnit::None) {
                return Result<DisplayUnitValue>::Failure(ErrorCode::TypeMismatch);
            }

            result.value = a.value * b.value;
            result.unit = a.unit != DisplayUnit::None ? a.unit : b.unit;
            return Result<DisplayUnitValue>::Success(result);
        }

        if (b.unit != DisplayUnit::None) {
            return Result<DisplayUnitValue>::Failure(ErrorCode::TypeMismatch);
        }

        if (b.value == 0.0) {
            return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
        }

        result.value = a.value / b.value;
        result.unit = a.unit;
        return Result<DisplayUnitValue>::Success(result);
    }

private:
    Result<DisplayUnitValue> Term() noexcept {
        auto left = Unary();
        if (!left) {
            return left;
        }

        DisplayUnitValue value = left.Value();
        while (current_.kind == UnitTokenKind::Star || current_.kind == UnitTokenKind::Slash) {
            const bool multiply = current_.kind == UnitTokenKind::Star;
            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            auto right = Unary();
            if (!right) {
                return right;
            }

            auto combined = MultiplyOrDivide(value, right.Value(), multiply);
            if (!combined) {
                return combined;
            }

            value = combined.Value();
        }

        return Result<DisplayUnitValue>::Success(value);
    }

    // 중첩 한 단계를 들어간다(상한을 넘으면 거짓).
    bool Enter() noexcept {
        return ++depth_ <= MaxUnitExpressionDepth;
    }

    Result<DisplayUnitValue> Unary() noexcept {
        if (current_.kind == UnitTokenKind::Plus || current_.kind == UnitTokenKind::Minus) {
            if (!Enter()) {
                return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
            }

            const bool negate = current_.kind == UnitTokenKind::Minus;
            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            auto operand = Unary();
            --depth_;
            if (!operand) {
                return operand;
            }

            DisplayUnitValue value = operand.Value();
            value.value = negate ? -value.value : value.value;
            return Result<DisplayUnitValue>::Success(value);
        }

        return Primary();
    }

    Result<DisplayUnitValue> Primary() noexcept {
        if (current_.kind == UnitTokenKind::Number) {
            const DisplayUnitValue value = current_.number;
            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            return Result<DisplayUnitValue>::Success(value);
        }

        if (current_.kind == UnitTokenKind::Open) {
            if (!Enter()) {
                return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            auto inner = Expression();
            --depth_;
            if (!inner) {
                return inner;
            }

            if (current_.kind != UnitTokenKind::Close) {
                return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto moved = Advance(); !moved) {
                return Result<DisplayUnitValue>::Failure(moved.Error());
            }

            return inner;
        }

        return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
    }

    UnitExpressionLexer lexer_;
    DisplayUnit inputUnit_;
    UnitToken current_{};
    usize depth_ = 0;
};

} // namespace

DisplayUnitSettings DefaultDisplayUnitSettings() noexcept {
    DisplayUnitSettings settings;
    const auto set = [&](DisplayUnitType type, DisplayUnit unit) noexcept {
        DisplayUnitSettings::TypeUnits& entry = settings.types[static_cast<usize>(type) - 1];
        entry.units[0] = unit;
        entry.count = 1;
    };
    set(DisplayUnitType::Distance, DisplayUnit::Centimeters);
    set(DisplayUnitType::Angle, DisplayUnit::Degrees);
    set(DisplayUnitType::Speed, DisplayUnit::MetersPerSecond);
    set(DisplayUnitType::AngularSpeed, DisplayUnit::DegreesPerSecond);
    set(DisplayUnitType::Acceleration, DisplayUnit::CentimetersPerSecondSquared);
    set(DisplayUnitType::Temperature, DisplayUnit::Celsius);
    set(DisplayUnitType::Mass, DisplayUnit::Kilograms);
    set(DisplayUnitType::Density, DisplayUnit::GramsPerCubicCentimeter);
    set(DisplayUnitType::Force, DisplayUnit::Newtons);
    set(DisplayUnitType::Torque, DisplayUnit::NewtonMeters);
    set(DisplayUnitType::Impulse, DisplayUnit::NewtonSeconds);
    set(DisplayUnitType::PositionalImpulse, DisplayUnit::KilogramCentimeters);
    set(DisplayUnitType::Frequency, DisplayUnit::Hertz);
    set(DisplayUnitType::DataSize, DisplayUnit::Megabytes);
    set(DisplayUnitType::LuminousFlux, DisplayUnit::Lumens);
    set(DisplayUnitType::ExposureValue, DisplayUnit::ExposureValue);
    set(DisplayUnitType::Time, DisplayUnit::Seconds);
    set(DisplayUnitType::Stress, DisplayUnit::MegaPascals);
    return settings;
}

DisplayUnitType DisplayUnitTypeOf(DisplayUnit unit) noexcept {
    return IsDisplayUnitValue(unit) ? DisplayUnitTypeTable[static_cast<usize>(unit) - 1]
                                    : DisplayUnitType::None;
}

bool AreDisplayUnitsCompatible(DisplayUnit from, DisplayUnit to) noexcept {
    return from == DisplayUnit::None || to == DisplayUnit::None ||
           DisplayUnitTypeOf(from) == DisplayUnitTypeOf(to);
}

Result<double> ConvertDisplayUnit(double value, DisplayUnit from, DisplayUnit to) noexcept {
    if ((from != DisplayUnit::None && !IsDisplayUnitValue(from)) ||
        (to != DisplayUnit::None && !IsDisplayUnitValue(to))) {
        return Result<double>::Failure(ErrorCode::InvalidArgument);
    }

    if (!AreDisplayUnitsCompatible(from, to)) {
        return Result<double>::Failure(ErrorCode::TypeMismatch);
    }

    if (from == DisplayUnit::None || to == DisplayUnit::None || from == to) {
        return Result<double>::Success(value);
    }

    if (DisplayUnitTypeOf(from) == DisplayUnitType::Temperature) {
        // 켈빈을 거친다(UE와 같다).
        double kelvin = value;
        if (from == DisplayUnit::Celsius) {
            kelvin = value + 273.15;
        } else if (from == DisplayUnit::Fahrenheit) {
            kelvin = (value + 459.67) * 5.0 / 9.0;
        }

        if (to == DisplayUnit::Celsius) {
            return Result<double>::Success(kelvin - 273.15);
        }

        if (to == DisplayUnit::Fahrenheit) {
            return Result<double>::Success(kelvin * 9.0 / 5.0 - 459.67);
        }

        return Result<double>::Success(kelvin);
    }

    return Result<double>::Success(value * DisplayUnificationFactor(from) *
                                   (1.0 / DisplayUnificationFactor(to)));
}

DisplayUnitValue BestFitDisplayUnit(double value, DisplayUnit unit) noexcept {
    const DisplayQuantumList list = DisplayQuantaFor(unit);
    DisplayUnitValue result{value, unit};
    if (list.count == 0) {
        return result;
    }

    usize current = 0;
    while (current < list.count && list.items[current].unit != unit) {
        ++current;
    }

    if (DisplayAbsolute(value) > 1.0) {
        // 큰 값은 더 큰 단위로(UE와 같다 — 1보다 작아지기 전까지).
        for (usize index = current; index < list.count; ++index) {
            if (list.items[index].factor == 0.0) {
                break;
            }

            const double next = result.value / list.items[index].factor;
            if (DisplayAbsolute(next) < 1.0) {
                break;
            }

            result.value = next;
            result.unit = list.items[index + 1].unit;
        }
    } else if (value != 0.0) {
        // 작은 값은 더 작은 단위로(1보다 커지면 멈춘다).
        for (usize index = current; index-- > 0;) {
            result.value *= list.items[index].factor;
            result.unit = list.items[index].unit;
            if (DisplayAbsolute(result.value) > 1.0) {
                break;
            }
        }
    }

    return result;
}

DisplayUnit ChooseDisplayUnit(double value, DisplayUnit storage, bool fixedUnits,
                              const DisplayUnitSettings& settings) noexcept {
    if (!IsDisplayUnitValue(storage) || fixedUnits || !settings.showUnits) {
        return storage;
    }

    const DisplayUnitSettings::TypeUnits& entry =
        settings.types[static_cast<usize>(DisplayUnitTypeOf(storage)) - 1];
    if (entry.count == 0) {
        return BestFitDisplayUnit(value, storage).unit;
    }

    if (entry.count == 1) {
        return entry.units[0];
    }

    // 크기가 1 이상이면서 자릿수가 가장 작은 단위, 모두 1보다 작으면 가장 큰 값의 단위다(UE
    // CalculateDisplayUnit).
    const double probe = value == 0.0 ? 1.0 : value;
    const auto magnitude = [&](DisplayUnit unit) noexcept {
        auto converted = ConvertDisplayUnit(probe, storage, unit);
        return converted ? DisplayAbsolute(converted.Value()) : 0.0;
    };
    // 다른 종류 단위는 보일 수 없으므로 건너뛴다(ValidateDisplayUnitSettings가 미리 거른다).
    DisplayUnit candidates[MaxDisplayUnitsPerType];
    usize count = 0;
    for (usize index = 0; index < entry.count && index < MaxDisplayUnitsPerType; ++index) {
        if (DisplayUnitTypeOf(entry.units[index]) == DisplayUnitTypeOf(storage)) {
            candidates[count++] = entry.units[index];
        }
    }

    if (count == 0) {
        return BestFitDisplayUnit(value, storage).unit;
    }

    usize best = 0;
    for (usize index = 0; index + 1 < count; ++index) {
        const double current = magnitude(candidates[best]);
        const double next = magnitude(candidates[index + 1]);
        if (current < 1.0 && next >= 1.0) {
            best = index + 1;
        } else if (current < 1.0 && next < 1.0) {
            if (next > current) {
                best = index + 1;
            }
        } else if (current >= 1.0 && next >= 1.0) {
            // UE는 log10을 비교한다 — 1 이상에서 log는 단조라 값 비교와 같다.
            if (next < current) {
                best = index + 1;
            }
        }
    }

    return candidates[best];
}

Result<void> ValidateDisplayUnitSettings(const DisplayUnitSettings& settings) noexcept {
    for (usize type = 0; type < DisplayUnitTypeCount; ++type) {
        const DisplayUnitSettings::TypeUnits& entry = settings.types[type];
        if (entry.count > MaxDisplayUnitsPerType) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < entry.count; ++index) {
            if (static_cast<usize>(DisplayUnitTypeOf(entry.units[index])) != type + 1) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

StringView DisplayUnitSymbol(DisplayUnit unit) noexcept {
    return IsDisplayUnitValue(unit) ? DisplayUnitSymbolTable[static_cast<usize>(unit) - 1]
                                    : StringView();
}

Result<DisplayUnitValue> EvaluateDisplayUnitExpression(StringView text, DisplayUnit inputUnit,
                                                       DisplayUnitValue current) noexcept {
    UnitExpressionEvaluator evaluator(text, inputUnit);
    if (auto started = evaluator.Start(); !started) {
        return Result<DisplayUnitValue>::Failure(started.Error());
    }

    // 맨 앞 `+= -= *= /=`은 지금 값과 나머지 식의 연산이다(UE Evaluate).
    const UnitTokenKind first = evaluator.Current().kind;
    const bool compound = first == UnitTokenKind::PlusAssign ||
                          first == UnitTokenKind::MinusAssign ||
                          first == UnitTokenKind::StarAssign || first == UnitTokenKind::SlashAssign;
    if (compound) {
        if (auto moved = evaluator.Advance(); !moved) {
            return Result<DisplayUnitValue>::Failure(moved.Error());
        }
    }

    auto value = evaluator.Expression();
    if (!value) {
        return value;
    }

    if (evaluator.Current().kind != UnitTokenKind::End) {
        return Result<DisplayUnitValue>::Failure(ErrorCode::InvalidArgument);
    }

    switch (first) {
    case UnitTokenKind::PlusAssign:
        return evaluator.AddOrSubtract(current, value.Value(), true);
    case UnitTokenKind::MinusAssign:
        return evaluator.AddOrSubtract(current, value.Value(), false);
    case UnitTokenKind::StarAssign:
        return UnitExpressionEvaluator::MultiplyOrDivide(current, value.Value(), true);
    case UnitTokenKind::SlashAssign:
        return UnitExpressionEvaluator::MultiplyOrDivide(current, value.Value(), false);
    default:
        return value;
    }
}

Result<double> ParseDisplayUnitInput(StringView text, DisplayUnit storage, DisplayUnit inputUnit,
                                     double currentStored) noexcept {
    auto evaluated =
        EvaluateDisplayUnitExpression(text, inputUnit, DisplayUnitValue{currentStored, storage});
    if (!evaluated) {
        return Result<double>::Failure(evaluated.Error());
    }

    const DisplayUnit source =
        evaluated.Value().unit == DisplayUnit::None ? inputUnit : evaluated.Value().unit;
    auto converted = ConvertDisplayUnit(evaluated.Value().value, source, storage);
    // 비유한 결과(넘침)는 저장하지 않는다.
    if (converted && !math::IsFinite(converted.Value())) {
        return Result<double>::Failure(ErrorCode::Overflow);
    }

    return converted;
}

} // namespace rocks
