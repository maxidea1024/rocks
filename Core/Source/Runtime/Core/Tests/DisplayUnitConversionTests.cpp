#include <Base/Compiler.h>
#include <Core/Math/DisplayUnitConversion.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 표시 단위 환산·선택·입력 식 시험이다(Docs/Design/EditorMetadata 2.4절 — CU1e2). 기대값은 UE 5.8
// UnitConversion.cpp 계수(통일 단위 — 길이 m, 질량 g, 시간 시 …)에서 손으로 계산했다.
using namespace rocks;
namespace display_unit_conversion_tests_file {

namespace {

using U = DisplayUnit;

bool Near(double actual, double expected, double tolerance = 1e-9) noexcept {
    const double scale = expected < 0.0 ? -expected : expected;
    const double difference = actual > expected ? actual - expected : expected - actual;
    return difference <= tolerance * (scale > 1.0 ? scale : 1.0);
}

bool Converts(double value, U from, U to, double expected) noexcept {
    auto converted = ConvertDisplayUnit(value, from, to);
    return converted && Near(converted.Value(), expected);
}

bool Parses(StringView text, U storage, U input, double current, double expected) noexcept {
    auto parsed = ParseDisplayUnitInput(text, storage, input, current);
    return parsed && Near(parsed.Value(), expected);
}

ErrorCode ParseError(StringView text, U storage, U input, double current = 0.0) noexcept {
    auto parsed = ParseDisplayUnitInput(text, storage, input, current);
    return parsed ? ErrorCode::None : parsed.Error();
}

} // namespace

// 종류마다 UE 계수 대조, 같은 종류만 환산(다르면 TypeMismatch), None은 그대로.
TEST(DisplayUnit_ConvertMatchesUnrealFactors) {
    CHECK(Converts(1.0, U::Meters, U::Centimeters, 100.0));
    CHECK(Converts(1.0, U::Kilometers, U::Centimeters, 100000.0));
    CHECK(Converts(1.0, U::Inches, U::Meters, 1.0 / 39.3700787));
    CHECK(Converts(1.0, U::Miles, U::Feet, 5280.0));
    CHECK(Converts(180.0, U::Degrees, U::Radians, math::Pi<double>));
    CHECK(Converts(1.0, U::MetersPerSecond, U::KilometersPerHour, 3.6));
    CHECK(Converts(100.0, U::CentimetersPerSecond, U::MetersPerSecond, 1.0));
    CHECK(Converts(1.0, U::RadiansPerSecond, U::DegreesPerSecond, 180.0 / math::Pi<double>));
    CHECK(Converts(100.0, U::CentimetersPerSecondSquared, U::MetersPerSecondSquared, 1.0));
    CHECK(Converts(0.0, U::Celsius, U::Kelvin, 273.15));
    CHECK(Converts(32.0, U::Fahrenheit, U::Celsius, 0.0));
    CHECK(Converts(100.0, U::Celsius, U::Fahrenheit, 212.0));
    CHECK(Converts(1.0, U::Kilograms, U::Grams, 1000.0));
    CHECK(Converts(1.0, U::Pounds, U::Grams, 16.0 * 28.3495));
    CHECK(Converts(1.0, U::GramsPerCubicCentimeter, U::KilogramsPerCubicMeter, 1000.0));
    CHECK(Converts(1.0, U::KilogramsForce, U::Newtons, 9.80665));
    CHECK(Converts(100.0, U::KilogramCentimetersPerSecondSquared, U::Newtons, 1.0));
    CHECK(Converts(1.0, U::NewtonMeters, U::KilogramCentimetersSquaredPerSecondSquared, 10000.0));
    CHECK(Converts(1.0, U::KilogramMeters, U::KilogramCentimeters, 100.0));
    CHECK(Converts(1.0, U::Megahertz, U::Hertz, 1000000.0));
    CHECK(Converts(60.0, U::RevolutionsPerMinute, U::Hertz, 1.0));
    CHECK(Converts(1.0, U::Gigabytes, U::Megabytes, 1024.0));
    CHECK(Converts(1.0, U::Hours, U::Seconds, 3600.0));
    CHECK(Converts(1.0, U::Days, U::Minutes, 1440.0));
    CHECK(Converts(100.0, U::Percentage, U::Multiplier, 1.0));
    CHECK(Converts(1.0, U::GigaPascals, U::MegaPascals, 1000.0));
    // 계수 없는 종류(밝기)는 같은 단위끼리만, 같은 종류의 다른 단위는 그대로다(UE와 같다).
    CHECK(Converts(5.0, U::CandelaPerMeter2, U::Nit, 5.0));
    CHECK(ConvertDisplayUnit(1.0, U::Lux, U::Candela).Error() == ErrorCode::TypeMismatch);
    CHECK(ConvertDisplayUnit(1.0, U::Meters, U::Kilograms).Error() == ErrorCode::TypeMismatch);
    CHECK(Converts(7.0, U::None, U::Meters, 7.0));
    CHECK(Converts(7.0, U::Seconds, U::None, 7.0));
    CHECK(ConvertDisplayUnit(1.0, static_cast<U>(200), U::Meters).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(DisplayUnitTypeOf(U::Kelvin) == DisplayUnitType::Temperature);
    CHECK(DisplayUnitTypeOf(U::None) == DisplayUnitType::None);
    CHECK(AreDisplayUnitsCompatible(U::Meters, U::Miles) &&
          !AreDisplayUnitsCompatible(U::Meters, U::Seconds) &&
          AreDisplayUnitsCompatible(U::None, U::Seconds));
}

// 모든 단위를 같은 종류의 다른 단위로 보냈다가 돌아오면 같은 값이다.
TEST(DisplayUnit_ConvertRoundTrips) {
    constexpr uint32 last = static_cast<uint32>(U::GigaPascals);
    for (uint32 from = 1; from <= last; ++from) {
        for (uint32 to = 1; to <= last; ++to) {
            const U a = static_cast<U>(from);
            const U b = static_cast<U>(to);
            if (!AreDisplayUnitsCompatible(a, b)) {
                continue;
            }

            auto there = ConvertDisplayUnit(123.456, a, b);
            REQUIRE(there);
            auto back = ConvertDisplayUnit(there.Value(), b, a);
            REQUIRE(back);
            CHECK(Near(back.Value(), 123.456, 1e-9));
        }
    }
}

// 최적 단위(UE QuantizeUnitsToBestFit): 큰 값은 큰 단위로, 작은 값은 작은 단위로, 계열 없는 단위는
// 그대로다.
TEST(DisplayUnit_BestFit) {
    DisplayUnitValue fit = BestFitDisplayUnit(1500.0, U::Centimeters);
    CHECK(fit.unit == U::Meters && Near(fit.value, 15.0));
    fit = BestFitDisplayUnit(150000.0, U::Centimeters);
    CHECK(fit.unit == U::Kilometers && Near(fit.value, 1.5));
    fit = BestFitDisplayUnit(0.5, U::Centimeters);
    CHECK(fit.unit == U::Millimeters && Near(fit.value, 5.0));
    fit = BestFitDisplayUnit(2048.0, U::Bytes);
    CHECK(fit.unit == U::Kilobytes && Near(fit.value, 2.0));
    fit = BestFitDisplayUnit(90.0, U::Seconds);
    CHECK(fit.unit == U::Minutes && Near(fit.value, 1.5));
    fit = BestFitDisplayUnit(0.0, U::Meters);
    CHECK(fit.unit == U::Meters && fit.value == 0.0);
    fit = BestFitDisplayUnit(5000.0, U::Celsius);
    CHECK(fit.unit == U::Celsius && fit.value == 5000.0);
    // 아래로 여러 칸·Days 경계·밀도 크기 순 사슬(UE 표의 값 오류를 따르지 않는다).
    fit = BestFitDisplayUnit(0.0005, U::Hours);
    CHECK(fit.unit == U::Seconds && Near(fit.value, 1.8));
    fit = BestFitDisplayUnit(48.0, U::Hours);
    CHECK(fit.unit == U::Days && Near(fit.value, 2.0));
    fit = BestFitDisplayUnit(2.0, U::GramsPerCubicCentimeter);
    CHECK(fit.unit == U::GramsPerCubicCentimeter && Near(fit.value, 2.0));
    fit = BestFitDisplayUnit(2000.0, U::GramsPerCubicCentimeter);
    CHECK(fit.unit == U::KilogramsPerCubicCentimeter && Near(fit.value, 2.0));
    fit = BestFitDisplayUnit(0.002, U::GramsPerCubicCentimeter);
    CHECK(fit.unit == U::KilogramsPerCubicMeter && Near(fit.value, 2.0));
    auto same = ConvertDisplayUnit(2.0, U::GramsPerCubicCentimeter, U::KilogramsPerCubicMeter);
    CHECK(same && Near(same.Value(), 2000.0));
    // rpm은 주파수 크기 맞춤 계열이 아니다.
    fit = BestFitDisplayUnit(6000.0, U::RevolutionsPerMinute);
    CHECK(fit.unit == U::RevolutionsPerMinute && fit.value == 6000.0);
}

// 모든 표시 약어는 다시 파싱하면 같은 단위다(보인 값을 고쳐 커밋해도 된다 — "hr"·"ns").
TEST(DisplayUnit_SymbolsParseBack) {
    constexpr uint32 last = static_cast<uint32>(U::GigaPascals);
    char text[64];
    for (uint32 index = 1; index <= last; ++index) {
        const U unit = static_cast<U>(index);
        const StringView symbol = DisplayUnitSymbol(unit);
        REQUIRE(symbol.ByteCount() + 2 < sizeof(text));
        text[0] = '1';
        for (usize at = 0; at < symbol.ByteCount(); ++at) {
            text[at + 1] = symbol.Data()[at];
        }

        auto value = EvaluateDisplayUnitExpression(StringView(text, symbol.ByteCount() + 1),
                                                   U::None, DisplayUnitValue{});
        CHECK(value && value.Value().unit == unit && value.Value().value == 1.0);
    }

    CHECK(DisplayUnitTypeOf(U::Micrometers) == DisplayUnitType::Distance);
    CHECK(DisplayUnitTypeOf(U::GigaPascals) == DisplayUnitType::Stress);
    CHECK(DisplayUnitTypeOf(U::Nit) == DisplayUnitType::Luminance);
    CHECK(DisplayUnitTypeOf(U::PixelsPerInch) == DisplayUnitType::PixelDensity);
}

// 표시 단위(UE CalculateDisplayUnit): 고정 단위·단위 끔은 저장 단위, 표시 단위 하나면 그것,
// 여럿이면 1 이상에서 가장 작은 값의 단위, 없으면 최적 단위.
TEST(DisplayUnit_ChooseDisplayUnit) {
    DisplayUnitSettings settings = DefaultDisplayUnitSettings();
    CHECK(ChooseDisplayUnit(3.0, U::Meters, false, settings) == U::Centimeters);
    CHECK(ChooseDisplayUnit(3.0, U::Meters, true, settings) == U::Meters);
    CHECK(ChooseDisplayUnit(3.0, U::Radians, false, settings) == U::Degrees);
    CHECK(ChooseDisplayUnit(3.0, U::None, false, settings) == U::None);
    // 표시 단위가 없는 종류(dB)는 최적 단위(계열 없음 — 그대로).
    CHECK(ChooseDisplayUnit(3.0, U::Decibels, false, settings) == U::Decibels);
    DisplayUnitSettings off = settings;
    off.showUnits = false;
    CHECK(ChooseDisplayUnit(3.0, U::Meters, false, off) == U::Meters);

    DisplayUnitSettings::TypeUnits& distance =
        settings.types[static_cast<usize>(DisplayUnitType::Distance) - 1];
    distance.units[0] = U::Centimeters;
    distance.units[1] = U::Meters;
    distance.units[2] = U::Kilometers;
    distance.count = 3;
    CHECK(ChooseDisplayUnit(250000.0, U::Centimeters, false, settings) == U::Kilometers);
    CHECK(ChooseDisplayUnit(50.0, U::Centimeters, false, settings) == U::Centimeters);
    CHECK(ChooseDisplayUnit(0.001, U::Centimeters, false, settings) == U::Centimeters);
    // 1 이상인 단위 둘 중 값이 작은 쪽(m 3 대 cm 300).
    CHECK(ChooseDisplayUnit(300.0, U::Centimeters, false, settings) == U::Meters);
    // 다른 종류 단위가 섞인 설정은 검증이 거르고 선택은 건너뛴다.
    CHECK(ValidateDisplayUnitSettings(settings));
    DisplayUnitSettings mixed = settings;
    mixed.types[static_cast<usize>(DisplayUnitType::Distance) - 1].units[1] = U::Seconds;
    CHECK(ValidateDisplayUnitSettings(mixed).Error() == ErrorCode::InvalidArgument);
    CHECK(ChooseDisplayUnit(250000.0, U::Centimeters, false, mixed) == U::Kilometers);
    CHECK(DisplayUnitSymbol(U::Celsius) == StringView("\xC2\xB0"
                                                      "C"));
    CHECK(DisplayUnitSymbol(U::Centimeters) == StringView("cm"));
    CHECK(DisplayUnitSymbol(U::None).IsEmpty());
}

// 입력 식(UE FUnitExpressionParser): 단위 약어(가장 긴 대소문자 무시 일치·공백·UTF-8),
// 사칙·괄호·단항, 단위 없는 항은 입력 단위, 맨 앞 += 등은 지금 저장 값과 연산.
TEST(DisplayUnit_ParseInputExpressions) {
    CHECK(Parses("0.5km", U::Centimeters, U::Centimeters, 0.0, 50000.0));
    CHECK(Parses("1m + 20cm", U::Centimeters, U::Centimeters, 0.0, 120.0));
    CHECK(Parses("1 m", U::Centimeters, U::Centimeters, 0.0, 100.0));
    CHECK(Parses("1KM", U::Centimeters, U::Centimeters, 0.0, 100000.0));
    CHECK(Parses("2 * 3cm", U::Centimeters, U::Meters, 0.0, 6.0));
    CHECK(Parses("10cm / 2", U::Centimeters, U::Centimeters, 0.0, 5.0));
    CHECK(Parses("(1 + 2) * 3", U::Centimeters, U::Meters, 0.0, 900.0));
    CHECK(Parses("-5", U::Centimeters, U::Centimeters, 0.0, -5.0));
    CHECK(Parses("--5", U::Centimeters, U::Centimeters, 0.0, 5.0));
    CHECK(Parses(".5", U::Centimeters, U::Centimeters, 0.0, 0.5));
    CHECK(Parses("1min", U::Seconds, U::Seconds, 0.0, 60.0));
    CHECK(Parses("1 ms", U::Seconds, U::Seconds, 0.0, 0.001));
    CHECK(Parses("1\xC2\xB5m", U::Micrometers, U::Micrometers, 0.0, 1.0));
    CHECK(Parses("90\xC2\xB0", U::Radians, U::Radians, 0.0, math::Pi<double> / 2.0));
    CHECK(Parses("32 F", U::Celsius, U::Celsius, 0.0, 0.0));
    CHECK(Parses("50 Fahrenheit", U::Celsius, U::Celsius, 0.0, 10.0));
    // 맨 앞 += -= *= /=: 지금 값은 저장 단위 값이다(UE는 단위 없는 값으로 본다 — 2.4절).
    CHECK(Parses("+=10", U::Centimeters, U::Centimeters, 5.0, 15.0));
    CHECK(Parses("+= 1m", U::Centimeters, U::Meters, 5.0, 105.0));
    CHECK(Parses("-= 2", U::Centimeters, U::Centimeters, 5.0, 3.0));
    CHECK(Parses("*= 2", U::Centimeters, U::Centimeters, 5.0, 10.0));
    CHECK(Parses("/= 4", U::Centimeters, U::Centimeters, 5.0, 1.25));
    // 입력 단위가 표시 단위(m)인 단위 없는 입력.
    CHECK(Parses("2", U::Centimeters, U::Meters, 0.0, 200.0));
    // 숫자는 가장 가까운 값으로 읽는다(누적 오차 없음).
    auto exact = ParseDisplayUnitInput("0.3", U::Meters, U::Meters, 0.0);
    CHECK(exact && exact.Value() == 0.3);
    exact = ParseDisplayUnitInput("1.23", U::Meters, U::Meters, 0.0);
    CHECK(exact && exact.Value() == 1.23);
    // 길이가 같은 후보는 대소문자까지 맞는 쪽(ns 나노초, Ns 뉴턴초), 표시 약어 hr.
    CHECK(Parses("1ns", U::Seconds, U::Seconds, 0.0, 0.000000001));
    CHECK(Parses("2 Ns", U::NewtonSeconds, U::NewtonSeconds, 0.0, 2.0));
    CHECK(Parses("1 hr", U::Seconds, U::Seconds, 0.0, 3600.0));
    // UE 길이 계수(1 in = 1/39.3700787 m)로 계산한 기대값이다.
    CHECK(Parses("60 mph", U::KilometersPerHour, U::KilometersPerHour, 0.0,
                 60.0 * 1760.0 * 3.0 * 12.0 / 39.3700787 / 1000.0));
    // 왼쪽 결합과 우선순위.
    CHECK(Parses("10 - 2 - 3", U::Meters, U::Meters, 0.0, 5.0));
    CHECK(Parses("2 * 3 + 4", U::Meters, U::Meters, 0.0, 10.0));
    CHECK(Parses("12 / 2 / 3", U::Meters, U::Meters, 0.0, 2.0));
    // 맨 앞 연산은 나머지 식 전체에 건다(UE와 다르다 — 2.4절).
    CHECK(Parses("*= 1 + 2", U::Meters, U::Meters, 5.0, 15.0));
    CHECK(Parses("-= 1 - 2", U::Meters, U::Meters, 5.0, 6.0));
}

// 입력 식 오류: 빈 식·문법·0으로 나눔은 InvalidArgument, 호환 안 되는 더하기, 단위끼리 곱하기,
// 단위로 나누기, 저장 단위와 다른 종류는 TypeMismatch.
TEST(DisplayUnit_ParseInputErrors) {
    CHECK(ParseError("", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1 +", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("(1", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1)", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("abc", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1 2", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1 / 0", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("/= 0", U::Meters, U::Meters, 3.0) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1m + 1kg", U::Meters, U::Meters) == ErrorCode::TypeMismatch);
    CHECK(ParseError("1m * 1m", U::Meters, U::Meters) == ErrorCode::TypeMismatch);
    CHECK(ParseError("1 / 1m", U::Meters, U::Meters) == ErrorCode::TypeMismatch);
    CHECK(ParseError("1s", U::Meters, U::Meters) == ErrorCode::TypeMismatch);
    CHECK(ParseError("1mx", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    CHECK(ParseError("1 m s", U::Meters, U::Meters) == ErrorCode::InvalidArgument);
    // 너무 큰 숫자는 Overflow, 깊은 중첩은 InvalidArgument(스택을 넘지 않는다).
    char huge[400];
    huge[0] = '1';
    for (usize index = 1; index < sizeof(huge); ++index) {
        huge[index] = '0';
    }

    CHECK(ParseError(StringView(huge, sizeof(huge)), U::Meters, U::Meters) == ErrorCode::Overflow);
    char nested[20001];
    for (usize index = 0; index < 20000; ++index) {
        nested[index] = index % 2 == 0 ? '(' : '-';
    }

    nested[20000] = '1';
    CHECK(ParseError(StringView(nested, sizeof(nested)), U::Meters, U::Meters) ==
          ErrorCode::InvalidArgument);
    char minus[20001];
    for (usize index = 0; index < 20000; ++index) {
        minus[index] = '-';
    }

    minus[20000] = '1';
    CHECK(ParseError(StringView(minus, sizeof(minus)), U::Meters, U::Meters) ==
          ErrorCode::InvalidArgument);
}

} // namespace display_unit_conversion_tests_file
