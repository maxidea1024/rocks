#pragma once

#include <Base/Compiler.h>
#include <Core/Math/DisplayUnit.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 표시 단위 환산·표시 단위 선택·입력 식 해석이다(Docs/Design/EditorMetadata 2.4절 — CU1e2). 숫자
// 입력 부품(UiToolkit 24장)이 저장 값(필드 Units)을 표시 단위로 보이고, 입력 "0.5km"·"1m + 20cm"를
// 저장 단위 값으로 바꾼다. UE Core/Private/Math/UnitConversion.cpp·Public/Math/UnitConversion.inl·
// Slate NumericUnitTypeInterface.inl과 같은 규칙이다(차이는 2.4절 — 호환 안 되는 환산은 오류,
// 정확한 계수, 설정은 인자).
//
// 사용 예(숫자 입력 부품):
//   const DisplayUnitSettings settings = DefaultDisplayUnitSettings();
//   const DisplayUnit shown = ChooseDisplayUnit(stored, DisplayUnit::Centimeters, false, settings);
//   auto text = ConvertDisplayUnit(stored, DisplayUnit::Centimeters, shown);   // 표시 값
//   auto typed = ParseDisplayUnitInput("1m + 20cm", DisplayUnit::Centimeters, shown, stored);
namespace rocks {

// 단위 종류다(UE EUnitType과 같은 순서 — None은 단위 없음).
enum class DisplayUnitType : uint8 {
    None,
    Distance,
    Angle,
    Speed,
    AngularSpeed,
    Acceleration,
    Temperature,
    Mass,
    Density,
    Force,
    Torque,
    Impulse,
    PositionalImpulse,
    Loudness,
    Frequency,
    DataSize,
    LuminousFlux,
    LuminousIntensity,
    Illuminance,
    Luminance,
    Time,
    PixelDensity,
    Multipliers,
    ExposureValue,
    Stress,
};

// None을 뺀 종류 수다(DisplayUnitSettings 표 크기).
inline constexpr usize DisplayUnitTypeCount = 24;

// 종류 하나에 둘 표시 단위 수 상한이다.
inline constexpr usize MaxDisplayUnitsPerType = 8;

// 값과 단위다(입력 식 결과·최적 단위 결과).
struct DisplayUnitValue {
    double value = 0.0;
    DisplayUnit unit = DisplayUnit::None;
};

// 표시 단위 설정이다(UE FUnitSettings — 전역이 아니라 편집기 설정이 가진다). showUnits가 거짓이면
// 단위를 보이지 않는다(저장 단위 그대로 — 소비처가 단위 문자열을 붙이지 않는다). units[종류 - 1]은
// 그 종류의 표시 단위 목록(앞 count개)이다. 비면 크기에 맞춘 최적 단위(BestFitDisplayUnit)다.
struct DisplayUnitSettings {
    struct TypeUnits {
        DisplayUnit units[MaxDisplayUnitsPerType]{};
        usize count = 0;
    };

    bool showUnits = true;
    TypeUnits types[DisplayUnitTypeCount]{};
};

// UE FUnitSettings 기본값이다(거리 cm, 각도 도, 속도 m/s, 각속도 도/s, 가속도 cm/s², 온도 섭씨,
// 질량 kg, 밀도 g/cm³, 힘 N, 토크 N·m, 임펄스 N·s, 위치 임펄스 kg·cm, 주파수 Hz, 데이터 MB, 광속
// lm, EV, 시간 초, 응력 MPa — UnitConversion.cpp:577-598).
ROCKS_CORE_API DisplayUnitSettings DefaultDisplayUnitSettings() noexcept;

ROCKS_CORE_API DisplayUnitType DisplayUnitTypeOf(DisplayUnit unit) noexcept;

// 두 단위를 서로 바꿀 수 있는지다(None은 어느 단위와도 된다 — UE Unspecified).
ROCKS_CORE_API bool AreDisplayUnitsCompatible(DisplayUnit from, DisplayUnit to) noexcept;

// value를 from 단위에서 to 단위로 바꾼다. 같은 단위·None이면 그대로다. 종류마다 통일 단위를 거친다
// (온도는 켈빈 아핀 변환, 계수 없는 종류는 그대로). 종류가 다르면 TypeMismatch다(UE는 값을 그대로
// 돌려준다 — 조용한 대체를 하지 않는다).
ROCKS_CORE_API Result<double> ConvertDisplayUnit(double value, DisplayUnit from,
                                                 DisplayUnit to) noexcept;

// value(unit)를 크기에 맞는 같은 계열 단위로 바꾼다(UE QuantizeUnitsToBestFit — 미터법·야드파운드
// 길이·질량, 밀도, 주파수, 데이터, 시간, 응력). 계열이 없는 단위는 그대로다.
ROCKS_CORE_API DisplayUnitValue BestFitDisplayUnit(double value, DisplayUnit unit) noexcept;

// 저장 단위 storage의 값 value를 보일 단위다(UE CalculateDisplayUnit·SetupFixedDisplay): fixedUnits
// (지정자 FixedUnits)면 storage, 단위를 보이지 않는 설정이면 storage, 그 종류 표시 단위가 하나면 그
// 단위, 여럿이면 크기가 1에 가까운 단위, 없으면 최적 단위다. None은 None이다.
ROCKS_CORE_API DisplayUnit ChooseDisplayUnit(double value, DisplayUnit storage, bool fixedUnits,
                                             const DisplayUnitSettings& settings) noexcept;

// 설정의 종류별 표시 단위가 그 종류 단위이고 수가 상한 안인지다(UE SetDisplayUnits가 거르는 것 —
// 아니면 InvalidArgument). ChooseDisplayUnit은 다른 종류 단위를 건너뛴다.
ROCKS_CORE_API Result<void>
ValidateDisplayUnitSettings(const DisplayUnitSettings& settings) noexcept;

// 단위의 표시 약어(UTF-8 — "cm"·"°"·"m/s²")다. None은 빈 문자열이다.
ROCKS_CORE_API StringView DisplayUnitSymbol(DisplayUnit unit) noexcept;

// 입력 식을 평가한다(UE FUnitExpressionParser — 2.4절 문법). 단위 없는 항은 inputUnit으로 보고,
// 맨 앞 `+= -= *= /=`은 current(지금 값과 단위)에 연산한다. 결과 단위가 None이면 단위 없는 식이다
// (호출자가 inputUnit으로 본다).
//
// 맨 앞 연산은 지금 값과 나머지 식 전체의 연산이다(`*= 1 + 2`는 current × 3 — UE는 토큰을 끼워
// current × 1 + 2가 된다, 2.4절). 괄호·단항 중첩은 64단계까지다.
//
// 오류: 문법 위반·빈 식·0으로 나눔·중첩 상한 초과 InvalidArgument, 숫자가 double 범위를 넘으면
// Overflow, 호환 안 되는 단위 더하기·빼기, 단위끼리 곱하기, 단위로 나누기 TypeMismatch.
ROCKS_CORE_API Result<DisplayUnitValue>
EvaluateDisplayUnitExpression(StringView text, DisplayUnit inputUnit,
                              DisplayUnitValue current) noexcept;

// 숫자 입력 칸의 입력 text를 저장 단위 storage 값으로 바꾼다(UE NumericUnitTypeInterface::
// FromString). inputUnit은 칸이 보인 단위(ChooseDisplayUnit 결과)이고 currentStored는 지금 저장
// 값이다(`+=`의 기준 — 저장 단위로 본다). 결과 단위가 storage와 호환되지 않으면 TypeMismatch,
// 결과가 유한하지 않으면 Overflow, 그 밖의 오류는 EvaluateDisplayUnitExpression과 같다.
ROCKS_CORE_API Result<double> ParseDisplayUnitInput(StringView text, DisplayUnit storage,
                                                    DisplayUnit inputUnit,
                                                    double currentStored) noexcept;

} // namespace rocks
