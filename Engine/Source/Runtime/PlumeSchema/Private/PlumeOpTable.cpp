#include <PlumeSchema/PlumeOpTable.h>

// 내장 연산 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.4절). UE
// FNiagaraOpInfo::Init(NiagaraEditorCommon.cpp)의 100개와 같은 순서·이름·핀·기본값 문자열이다.
// 이 파일은 그 표를 옮겨 적은 것이다 — 항목을 고치면 6.11.4절과 시험(PlumeSchemaCatalogTests)도
// 맞춘다. 기본값은 UE 문자열에서 공백을 뺀 것이다(행렬 기본값의 줄 이어쓰기 탭 포함).
namespace rocks {

namespace {

constexpr PlumeOpPin OpNumericAddInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericAddOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericSubtractInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericSubtractOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericMulInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMulOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDivInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDivOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMaddInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
    {"C", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericMaddOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLerpInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
    {"C", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericLerpOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericRcpFastInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRcpFastOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRcpInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRcpOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRSqrtInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRSqrtOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSqrtInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSqrtOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericOneMinusInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericOneMinusOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericNegateInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericNegateOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericAbsInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericAbsOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericExpInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericExpOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericExp2Inputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericExp2Outputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLogInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLogOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLog2Inputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLog2Outputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineInputs[] = {
    {"Angle", PlumeTypes::Float, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSineDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineInputs[] = {
    {"Angle", PlumeTypes::Float, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCosineDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentInputs[] = {
    {"Angle", PlumeTypes::Float, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTangentDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcSineDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericPIOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTWOPIOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcCosineDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentRadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentRadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentDegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangentDegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2Inputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Period", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2Outputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2RadiansInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2RadiansOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2DegreesInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericArcTangent2DegreesOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDegreesToRadiansInputs[] = {
    {"A", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDegreesToRadiansOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRadiansToDegreesInputs[] = {
    {"A", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRadiansToDegreesOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCeilInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCeilOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFloorInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFloorOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRoundInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRoundOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFModInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFModOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFModFastInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFModFastOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFracInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericFracOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTruncInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericTruncOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericClampInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Min", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Max", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericClampOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMinInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMinOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMaxInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericMaxOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericPowInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericPowOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSignInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSignOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericStepInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericStepOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericNoiseInputs[] = {
    {"X", PlumeTypes::GenericNumeric, false, "0.0"},
};

constexpr PlumeOpPin OpNumericNoiseOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDotInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDotOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericNormalizeInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericNormalizeOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLengthInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericLengthOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDistancePosInputs[] = {
    {"A", PlumeTypes::Position, false, "1.0"},
    {"B", PlumeTypes::Position, false, "1.0"},
};

constexpr PlumeOpPin OpNumericDistancePosOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandIntegerInputs[] = {
    {"Max", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandIntegerOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandFloatInputs[] = {
    {"Max", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericRandFloatOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSeededRandInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Seed 1", PlumeTypes::Int, false, "0"},
    {"Seed 2", PlumeTypes::Int, false, "0"},
    {"Seed 3", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpNumericSeededRandOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSeededRandIntegerInputs[] = {
    {"Max", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Seed 1", PlumeTypes::Int, false, "0"},
    {"Seed 2", PlumeTypes::Int, false, "0"},
    {"Seed 3", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpNumericSeededRandIntegerOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericSeededRandFloatInputs[] = {
    {"Max", PlumeTypes::GenericNumeric, false, "1.0"},
    {"Seed 1", PlumeTypes::Int, false, "0"},
    {"Seed 2", PlumeTypes::Int, false, "0"},
    {"Seed 3", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpNumericSeededRandFloatOutputs[] = {
    {"Result", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericHashIntegerInputs[] = {
    {"A", PlumeTypes::Int, false, "0.0"},
    {"B", PlumeTypes::Int, false, "0.0"},
};

constexpr PlumeOpPin OpNumericHashIntegerOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1.0"},
};

constexpr PlumeOpPin OpNumericHashFloatInputs[] = {
    {"A", PlumeTypes::Int, false, "0.0"},
    {"B", PlumeTypes::Int, false, "0.0"},
};

constexpr PlumeOpPin OpNumericHashFloatOutputs[] = {
    {"Result", PlumeTypes::Float, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpLTInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpLTOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpLEInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpLEOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpGTInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpGTOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpGEInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpGEOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpEQInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpEQOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpNEQInputs[] = {
    {"A", PlumeTypes::GenericNumeric, false, "0.0"},
    {"B", PlumeTypes::GenericNumeric, false, "1.0"},
};

constexpr PlumeOpPin OpNumericCmpNEQOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "1.0"},
};

constexpr PlumeOpPin OpIntegerBitAndInputs[] = {
    {"A", PlumeTypes::Int, false, "0"},
    {"B", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitAndOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitOrInputs[] = {
    {"A", PlumeTypes::Int, false, "0"},
    {"B", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitOrOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitXOrInputs[] = {
    {"A", PlumeTypes::Int, false, "0"},
    {"B", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitXOrOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitNotInputs[] = {
    {"A", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitNotOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitLShiftInputs[] = {
    {"A", PlumeTypes::Int, false, "1"},
    {"B", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitLShiftOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitRShiftInputs[] = {
    {"A", PlumeTypes::Int, false, "1"},
    {"B", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerBitRShiftOutputs[] = {
    {"Result", PlumeTypes::Int, false, "1"},
};

constexpr PlumeOpPin OpIntegerSelectStaticIntInputs[] = {
    {"A", PlumeTypes::Bool, true, "false"},
    {"B", PlumeTypes::Int, true, "0"},
    {"C", PlumeTypes::Int, true, "0"},
};

constexpr PlumeOpPin OpIntegerSelectStaticIntOutputs[] = {
    {"Result", PlumeTypes::Int, true, "0"},
};

constexpr PlumeOpPin OpIntegerEnumEqInputs[] = {
    {"A", PlumeTypes::Int, false, "0"},
    {"B", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpIntegerEnumEqOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "0"},
};

constexpr PlumeOpPin OpIntegerEnumNEqInputs[] = {
    {"A", PlumeTypes::Int, false, "0"},
    {"B", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpIntegerEnumNEqOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "0"},
};

constexpr PlumeOpPin OpBooleanLogicAndInputs[] = {
    {"A", PlumeTypes::Bool, false, "false"},
    {"B", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicAndOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicOrInputs[] = {
    {"A", PlumeTypes::Bool, false, "false"},
    {"B", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicOrOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicNotInputs[] = {
    {"A", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicNotOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicEqInputs[] = {
    {"A", PlumeTypes::Bool, false, "false"},
    {"B", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicEqOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicNEqInputs[] = {
    {"A", PlumeTypes::Bool, false, "false"},
    {"B", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpBooleanLogicNEqOutputs[] = {
    {"Result", PlumeTypes::Bool, false, "true"},
};

constexpr PlumeOpPin OpMatrixTransposeInputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixTransposeOutputs[] = {
    {"Result", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow0Inputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow0Outputs[] = {
    {"Result", PlumeTypes::Vec4, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow1Inputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow1Outputs[] = {
    {"Result", PlumeTypes::Vec4, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow2Inputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow2Outputs[] = {
    {"Result", PlumeTypes::Vec4, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow3Inputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixRow3Outputs[] = {
    {"Result", PlumeTypes::Vec4, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixMatrixMultiplyInputs[] = {
    {"A", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
    {"B", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixMatrixMultiplyOutputs[] = {
    {"Result", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpMatrixMatrixVectorMultiplyInputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
    {"V", PlumeTypes::Vec4, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpMatrixMatrixVectorMultiplyOutputs[] = {
    {"Result", PlumeTypes::Vec4, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpMatrixTransformPositionInputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
    {"V", PlumeTypes::Position, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpMatrixTransformPositionOutputs[] = {
    {"Result", PlumeTypes::Position, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpMatrixTransformVectorInputs[] = {
    {"M", PlumeTypes::Matrix, false,
     "1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0"},
    {"V", PlumeTypes::Vec3, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpMatrixTransformVectorOutputs[] = {
    {"Result", PlumeTypes::Vec3, false, "1.0,1.0,1.0"},
};

constexpr PlumeOpPin OpVector3CrossInputs[] = {
    {"A", PlumeTypes::Vec3, false, "1.0,0.0,0.0"},
    {"B", PlumeTypes::Vec3, false, "0.0,1.0,0.0"},
};

constexpr PlumeOpPin OpVector3CrossOutputs[] = {
    {"Result", PlumeTypes::Vec3, false, "0.0,0.0,1.0"},
};

constexpr PlumeOpPin OpUtilExecIndexOutputs[] = {
    {"Result", PlumeTypes::Int, false, "0"},
};

constexpr PlumeOpPin OpUtilSpawnInterpolationOutputs[] = {
    {"Result", PlumeTypes::Float, false, "0"},
};

constexpr PlumeOp PlumeOpEntries[] = {
    PlumeOp{.name = "Numeric::Add",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Add",
            .compactName = "+",
            .description = "Result = A + B",
            .keywords = "+",
            .alternateSearchName = "+",
            .inputs = Span<const PlumeOpPin>(OpNumericAddInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericAddOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::GenericNumeric,
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Add},
    PlumeOp{.name = "Numeric::Subtract",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Subtract",
            .compactName = "-",
            .description = "Result = A - B",
            .keywords = "-",
            .alternateSearchName = "-",
            .inputs = Span<const PlumeOpPin>(OpNumericSubtractInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSubtractOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::GenericNumeric,
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Subtract},
    PlumeOp{.name = "Numeric::Mul",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Multiply",
            .compactName = "\xC3\x97",
            .description = "Result = A * B",
            .keywords = "*",
            .alternateSearchName = "*",
            .inputs = Span<const PlumeOpPin>(OpNumericMulInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericMulOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::GenericNumeric,
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Div",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Divide",
            .compactName = "\xC3\xB7",
            .description = "Result = A / B",
            .keywords = "/",
            .alternateSearchName = "/",
            .inputs = Span<const PlumeOpPin>(OpNumericDivInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericDivOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Madd",
            .category = PlumeOpCategory::Numeric,
            .displayName = "MultiplyAdd",
            .compactName = "(A\xC3\x97"
                           "B)+C",
            .description = "Result = (A * B) + C",
            .keywords = "",
            .alternateSearchName = "*+",
            .inputs = Span<const PlumeOpPin>(OpNumericMaddInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericMaddOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = true,
            .positionRule = PlumeOpPositionRule::MultiplyAdd},
    PlumeOp{.name = "Numeric::Lerp",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Lerp",
            .compactName = "Lerp",
            .description = "Result = (A * (1 - Alpha)) + (B * Alpha)",
            .keywords = "lerp linear interpolate",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericLerpInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericLerpOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = true,
            .positionRule = PlumeOpPositionRule::Lerp},
    PlumeOp{
        .name = "Numeric::RcpFast",
        .category = PlumeOpCategory::Numeric,
        .displayName = "Reciprocal Fast",
        .compactName = "Rcp Fast",
        .description =
            "12-bits of accuracy, but faster. Result = 1 / A using Newton/Raphson approximation.",
        .keywords = "",
        .alternateSearchName = "",
        .inputs = Span<const PlumeOpPin>(OpNumericRcpFastInputs),
        .outputs = Span<const PlumeOpPin>(OpNumericRcpFastOutputs),
        .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
        .supportsAddedInputs = false,
        .addedInputType = PlumeTypeId{},
        .supportsStaticResolution = false,
        .numericsCanBeIntegers = true,
        .numericsCanBeFloats = true,
        .showPinNamesInCompactMode = false,
        .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Rcp",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Reciprocal",
            .compactName = "Reciprocal",
            .description = "More accurate than Reciprocal Fast. Result = 1 / A",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRcpInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRcpOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::RSqrt",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Reciprocal Sqrt",
            .compactName = "Rcp Sqrt",
            .description = "Result = 1 / sqrt(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRSqrtInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRSqrtOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Sqrt",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Sqrt",
            .compactName = "Sqrt",
            .description = "Result = sqrt(A)",
            .keywords = "sqrt",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSqrtInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSqrtOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::OneMinus",
            .category = PlumeOpCategory::Numeric,
            .displayName = "One Minus",
            .compactName = "1-A",
            .description = "Result = 1 - A",
            .keywords = "1-x",
            .alternateSearchName = "1-",
            .inputs = Span<const PlumeOpPin>(OpNumericOneMinusInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericOneMinusOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = true,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Negate",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Negate",
            .compactName = "-A",
            .description = "Result = -A",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericNegateInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericNegateOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = true,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Abs",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Abs",
            .compactName = "Abs",
            .description = "Result = abs(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericAbsInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericAbsOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Exp",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Exp",
            .compactName = "Exp",
            .description = "Result = exp(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericExpInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericExpOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Exp2",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Exp2",
            .compactName = "Exp2",
            .description = "Result = exp2(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericExp2Inputs),
            .outputs = Span<const PlumeOpPin>(OpNumericExp2Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Log",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Log",
            .compactName = "Log",
            .description = "Result = log(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericLogInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericLogOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Log2",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Log2",
            .compactName = "Log2",
            .description = "Result = log2(A)",
            .keywords = "log2",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericLog2Inputs),
            .outputs = Span<const PlumeOpPin>(OpNumericLog2Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Sine",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Sine",
            .compactName = "",
            .description = "Result = sin(Angle*(TWO_PI/Period))",
            .keywords = "sine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSineInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSineOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Sine(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Sine(Radians)",
            .compactName = "Sin(R)",
            .description = "Result = sin(AngleInRadians)",
            .keywords = "sine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSineRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSineRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Sine(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Sine(Degrees)",
            .compactName = "Sin(D)",
            .description = "Result = sin(AngleInDegrees*DegreesToRadians)",
            .keywords = "sine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSineDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSineDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Cosine",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Cosine",
            .compactName = "",
            .description = "Result = cos(Angle*(TWO_PI/Period))",
            .keywords = "Cosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCosineInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCosineOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Cosine(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Cosine(Radians)",
            .compactName = "Cos(R)",
            .description = "Result = cos(AngleInRadians)",
            .keywords = "Cosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCosineRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCosineRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Cosine(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Cosine(Degrees)",
            .compactName = "Cos(D)",
            .description = "Result = cos(AngleInDegrees*DegreesToRadians)",
            .keywords = "Cosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCosineDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCosineDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Tangent",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Tangent",
            .compactName = "",
            .description = "Result = tan(Angle*(TWO_PI/Period))",
            .keywords = "Tangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericTangentInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericTangentOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Tangent(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Tangent(Radians)",
            .compactName = "Tan(R)",
            .description = "Result = tan(AngleInRadians)",
            .keywords = "Tangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericTangentRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericTangentRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Tangent(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Tangent(Degrees)",
            .compactName = "Tan(D)",
            .description = "Result = tan(AngleInDegrees*DegreesToRadians)",
            .keywords = "Tangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericTangentDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericTangentDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcSine",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcSine",
            .compactName = "",
            .description = "Result = asin(A)*(Period/TWO_PI)",
            .keywords = "ArcSine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcSineInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcSineOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcSine(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcSine(Radians)",
            .compactName = "ArcSin(R)",
            .description = "Result = asin(A)",
            .keywords = "ArcSine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcSineRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcSineRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcSine(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcSine(Degrees)",
            .compactName = "ArcSin(D)",
            .description = "Result = asin(A)*RadiansToDegrees",
            .keywords = "ArcSine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcSineDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcSineDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::PI",
            .category = PlumeOpCategory::Numeric,
            .displayName = "PI",
            .compactName = "\xCF\x80",
            .description = "The constant PI",
            .keywords = "pi",
            .alternateSearchName = "",
            .inputs = {},
            .outputs = Span<const PlumeOpPin>(OpNumericPIOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::TWO_PI",
            .category = PlumeOpCategory::Numeric,
            .displayName = "TWO_PI",
            .compactName = "2 \xCF\x80",
            .description = "The constant PI * 2",
            .keywords = "pi",
            .alternateSearchName = "",
            .inputs = {},
            .outputs = Span<const PlumeOpPin>(OpNumericTWOPIOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::ArcCosine",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcCosine",
            .compactName = "",
            .description = "Result = acos(A)*(Period/TWO_PI)",
            .keywords = "ArcCosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcCosineInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcCosineOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcCosine(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcCosine(Radians)",
            .compactName = "ArcCos(R)",
            .description = "Result = acos(A)",
            .keywords = "ArcCosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcCosineRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcCosineRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcCosine(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcCosine(Degrees)",
            .compactName = "ArcCos(D)",
            .description = "Result = acos(A)*RadiansToDegrees",
            .keywords = "ArcCosine",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcCosineDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcCosineDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent",
            .compactName = "",
            .description = "Result = atan(A)*(Period/TWO_PI)",
            .keywords = "ArcTangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangentInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangentOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent(Radians)",
            .compactName = "ArcTan(R)",
            .description = "Result = atan(A)",
            .keywords = "ArcTangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangentRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangentRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent(Degrees)",
            .compactName = "ArcTan(D)",
            .description = "Result = atan(A)*RadiansToDegrees",
            .keywords = "ArcTangent",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangentDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangentDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent2",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent2",
            .compactName = "",
            .description = "ResultInPeriod = Period * atan2(A, B) / 2PI",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangent2Inputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangent2Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent2(Radians)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent2(Radians)",
            .compactName = "",
            .description = "ResultInRadians = atan2(A, B)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangent2RadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangent2RadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::ArcTangent2(Degrees)",
            .category = PlumeOpCategory::Numeric,
            .displayName = "ArcTangent2(Degrees)",
            .compactName = "",
            .description = "ResultInPeriod = 180 * atan2(A, B) / PI",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericArcTangent2DegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericArcTangent2DegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::DegreesToRadians",
            .category = PlumeOpCategory::Numeric,
            .displayName = "DegreesToRadians",
            .compactName = "DegToRad",
            .description = "Degrees to Radians",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericDegreesToRadiansInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericDegreesToRadiansOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::RadiansToDegrees",
            .category = PlumeOpCategory::Numeric,
            .displayName = "RadiansToDegrees",
            .compactName = "RadToDeg",
            .description = "Radians to Degrees",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRadiansToDegreesInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRadiansToDegreesOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Ceil",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Ceil",
            .compactName = "Ceil",
            .description = "Rounds A to the nearest integer higher than A.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCeilInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCeilOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Floor",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Floor",
            .compactName = "Floor",
            .description = "Rounds A to the nearest integer lower than A.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericFloorInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericFloorOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Round",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Round",
            .compactName = "Round",
            .description = "Rounds A to the nearest integer.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRoundInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRoundOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::FMod",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Modulo",
            .compactName = "%",
            .description = "Result = A % B (Modulo)",
            .keywords = "%",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericFModInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericFModOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::FModFast",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Modulo Fast",
            .compactName = "",
            .description = "Result = A % B. May be less precise than regular FMod.",
            .keywords = "%",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericFModFastInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericFModFastOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Frac",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Frac",
            .compactName = "Frac",
            .description = "Result = frac(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericFracInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericFracOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Trunc",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Trunc",
            .compactName = "Trunc",
            .description = "Result = trunc(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericTruncInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericTruncOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Clamp",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Clamp",
            .compactName = "",
            .description = "Result = clamp(A, Min, Max)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericClampInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericClampOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Clamp},
    PlumeOp{.name = "Numeric::Min",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Min",
            .compactName = "Min",
            .description = "Result = min(A, B)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericMinInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericMinOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::GenericNumeric,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Min},
    PlumeOp{.name = "Numeric::Max",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Max",
            .compactName = "Max",
            .description = "Result = max(A, B)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericMaxInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericMaxOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Custom,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::GenericNumeric,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Max},
    PlumeOp{.name = "Numeric::Pow",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Pow",
            .compactName = "",
            .description = "Result = pow(A, B). When A < 0, it will be clamped to 0.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericPowInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericPowOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Sign",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Sign",
            .compactName = "Sign",
            .description = "Result = sign(A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSignInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSignOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Step",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Step",
            .compactName = "Step",
            .description = "Result = step(0, A)",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericStepInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericStepOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Noise",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Noise",
            .compactName = "",
            .description = "A continuous pseudo random noise function.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericNoiseInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericNoiseOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Scalar,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Dot",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Dot",
            .compactName = "Dot",
            .description = "Dot product of two vectors.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericDotInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericDotOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Scalar,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Normalize",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Normalize",
            .compactName = "Normalize",
            .description = "Normalizes the passed value.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericNormalizeInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericNormalizeOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Length",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Length",
            .compactName = "Len",
            .description = "Returns the length of the passed value.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericLengthInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericLengthOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Scalar,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::DistancePos",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Distance",
            .compactName = "",
            .description = "Returns the distance between two positions.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericDistancePosInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericDistancePosOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::None,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Numeric::Rand",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Random",
            .compactName = "",
            .description = "Returns a non-deterministic random value between 0 and A.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRandInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRandOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Rand Integer",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Random Integer",
            .compactName = "",
            .description = "Returns a non-deterministic random integer value between 0 and Max-1",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRandIntegerInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRandIntegerOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = false,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Rand Float",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Random Float",
            .compactName = "",
            .description = "Returns a non-deterministic random float value between 0 and Max",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericRandFloatInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericRandFloatOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = false,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::SeededRand",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Seeded Random",
            .compactName = "",
            .description = "Returns a deterministic random value between 0 and A.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSeededRandInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSeededRandOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::SeededRand Integer",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Seeded Integer Random",
            .compactName = "",
            .description = "Returns a deterministic random integer value between 0 and Max-1.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSeededRandIntegerInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSeededRandIntegerOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = false,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::SeededRand Float",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Seeded Float Random",
            .compactName = "",
            .description = "Returns a deterministic random float value between 0 and Max.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericSeededRandFloatInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericSeededRandFloatOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = false,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Hash Integer",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Hash Integer",
            .compactName = "",
            .description = "Returns a hashed value for the given inputs. The output is in the "
                           "range 0 to (2^31 - 1).",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericHashIntegerInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericHashIntegerOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::Hash Float",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Hash Float",
            .compactName = "",
            .description = "Returns a hashed value for the given inputs. The result is normalized "
                           "to the range 0 (inclusive) to 1 (exclusive).",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericHashFloatInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericHashFloatOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::NoPosition},
    PlumeOp{.name = "Numeric::CmpLT",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Less Than",
            .compactName = "<",
            .description = "Result = A < B",
            .keywords = "<",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpLTInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpLTOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Numeric::CmpLE",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Less Than Or Equal",
            .compactName = "<=",
            .description = "Result = A <= B",
            .keywords = "<=",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpLEInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpLEOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Numeric::CmpGT",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Greater Than",
            .compactName = ">",
            .description = "Result = A > B",
            .keywords = ">",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpGTInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpGTOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Numeric::CmpGE",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Greater Than Or Equal",
            .compactName = ">=",
            .description = "Result = A >= B",
            .keywords = ">=",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpGEInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpGEOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Numeric::CmpEQ",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Equal",
            .compactName = "==",
            .description = "Result = A == B",
            .keywords = "==",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpEQInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpEQOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Numeric::CmpNEQ",
            .category = PlumeOpCategory::Numeric,
            .displayName = "Not Equal",
            .compactName = "!=",
            .description = "Result = A != B",
            .keywords = "!=",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpNumericCmpNEQInputs),
            .outputs = Span<const PlumeOpPin>(OpNumericCmpNEQOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false,
            .positionRule = PlumeOpPositionRule::Compare},
    PlumeOp{.name = "Integer::BitAnd",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise AND",
            .compactName = "",
            .description = "Result = A & B",
            .keywords = "&",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitAndInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitAndOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::BitOr",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise OR",
            .compactName = "",
            .description = "Result = A | B",
            .keywords = "|",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitOrInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitOrOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::BitXOr",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise XOR",
            .compactName = "",
            .description = "Result = A ^ B",
            .keywords = "^",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitXOrInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitXOrOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::BitNot",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise NOT",
            .compactName = "",
            .description = "Result =  ~B",
            .keywords = "~",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitNotInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitNotOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::BitLShift",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise Left Shift",
            .compactName = "",
            .description = "Shifts A left by B bits, padding with zeroes on the right. B should be "
                           "between 0 and 31 or there will be undefined behavior.",
            .keywords = "<<",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitLShiftInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitLShiftOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::BitRShift",
            .category = PlumeOpCategory::Integer,
            .displayName = "Bitwise Right Shift",
            .compactName = "",
            .description =
                "Shifts A right by B bits, taking the sign bit and propagating it to fill in on "
                "left (i.e. negative numbers fill with 1's, positive fill with 0's. B should be "
                "between 0 and 31 or there will be undefined behavior.",
            .keywords = ">>",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerBitRShiftInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerBitRShiftOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Int,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::SelectStaticInt",
            .category = PlumeOpCategory::Integer,
            .displayName = "Select Int (Static)",
            .compactName = "",
            .description = "Result = A ? B : C",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerSelectStaticIntInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerSelectStaticIntOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::EnumEq",
            .category = PlumeOpCategory::Integer,
            .displayName = "Enum Equal",
            .compactName = "==",
            .description = "Result = A == B",
            .keywords = "==",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerEnumEqInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerEnumEqOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Integer::EnumNEq",
            .category = PlumeOpCategory::Integer,
            .displayName = "Enum Not Equal",
            .compactName = "!=",
            .description = "Result = A != B",
            .keywords = "!=",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpIntegerEnumNEqInputs),
            .outputs = Span<const PlumeOpPin>(OpIntegerEnumNEqOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Boolean::LogicAnd",
            .category = PlumeOpCategory::Boolean,
            .displayName = "Logic AND",
            .compactName = "",
            .description = "Result = A && B",
            .keywords = "&&",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpBooleanLogicAndInputs),
            .outputs = Span<const PlumeOpPin>(OpBooleanLogicAndOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Bool,
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Boolean::LogicOr",
            .category = PlumeOpCategory::Boolean,
            .displayName = "Logic OR",
            .compactName = "",
            .description = "Logic = A || B",
            .keywords = "||",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpBooleanLogicOrInputs),
            .outputs = Span<const PlumeOpPin>(OpBooleanLogicOrOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Bool,
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Boolean::LogicNot",
            .category = PlumeOpCategory::Boolean,
            .displayName = "Logic NOT",
            .compactName = "",
            .description = "Result = !B",
            .keywords = "!",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpBooleanLogicNotInputs),
            .outputs = Span<const PlumeOpPin>(OpBooleanLogicNotOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Boolean::LogicEq",
            .category = PlumeOpCategory::Boolean,
            .displayName = "Bool Equal",
            .compactName = "==",
            .description = "Result = A == B",
            .keywords = "==",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpBooleanLogicEqInputs),
            .outputs = Span<const PlumeOpPin>(OpBooleanLogicEqOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Boolean::LogicNEq",
            .category = PlumeOpCategory::Boolean,
            .displayName = "Bool Not Equal",
            .compactName = "!=",
            .description = "Result = A != B",
            .keywords = "!=",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpBooleanLogicNEqInputs),
            .outputs = Span<const PlumeOpPin>(OpBooleanLogicNEqOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = true,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::Transpose",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Transpose",
            .compactName = "",
            .description = "Returns the trasnpose of the passd matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixTransposeInputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixTransposeOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::Row0",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Row 0",
            .compactName = "",
            .description = "Returns Row 0 of this matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixRow0Inputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixRow0Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::Row1",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Row 1",
            .compactName = "",
            .description = "Returns Row 1 of this matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixRow1Inputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixRow1Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::Row2",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Row 2",
            .compactName = "",
            .description = "Returns Row 2 of this matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixRow2Inputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixRow2Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::Row3",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Row 3",
            .compactName = "",
            .description = "Returns Row 3 of this matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixRow3Inputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixRow3Outputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::MatrixMultiply",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Multiply (Matrix * Matrix)",
            .compactName = "",
            .description = "Multiplies one matrix by another.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixMatrixMultiplyInputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixMatrixMultiplyOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = true,
            .addedInputType = PlumeTypes::Matrix,
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::MatrixVectorMultiply",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Multiply (Matrix * Vector4)",
            .compactName = "",
            .description = "Multiplies a matrix by a vector4.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixMatrixVectorMultiplyInputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixMatrixVectorMultiplyOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::TransformPosition",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Matrix Transform Position",
            .compactName = "",
            .description = "Transforms a position vector, meaning it multiplies it with the full "
                           "matrix, including translation.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixTransformPositionInputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixTransformPositionOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Matrix::TransformVector",
            .category = PlumeOpCategory::Matrix,
            .displayName = "Matrix Transform Vector",
            .compactName = "",
            .description = "Transforms a Vector3 as a vector, meaning it does not apply the "
                           "translation part of the matrix.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpMatrixTransformVectorInputs),
            .outputs = Span<const PlumeOpPin>(OpMatrixTransformVectorOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Vector3::Cross",
            .category = PlumeOpCategory::Vector3,
            .displayName = "Cross",
            .compactName = "Cross",
            .description = "Cross product of two vectors.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = Span<const PlumeOpPin>(OpVector3CrossInputs),
            .outputs = Span<const PlumeOpPin>(OpVector3CrossOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Util::ExecIndex",
            .category = PlumeOpCategory::Util,
            .displayName = "Execution Index",
            .compactName = "",
            .description = "Returns the index of this particle in the current execution. For "
                           "example, in a spawn script this gives the index of the particle being "
                           "spawned which can be used to interpolate it's position.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = {},
            .outputs = Span<const PlumeOpPin>(OpUtilExecIndexOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
    PlumeOp{.name = "Util::SpawnInterpolation",
            .category = PlumeOpCategory::Util,
            .displayName = "Spawn Interpolation",
            .compactName = "",
            .description =
                "Returns the fraction used for interpolated spawning. i.e. A fraction defining "
                "where this particle was spawned between this frame and the last.",
            .keywords = "",
            .alternateSearchName = "",
            .inputs = {},
            .outputs = Span<const PlumeOpPin>(OpUtilSpawnInterpolationOutputs),
            .numericOutputMode = PlumeNumericOutputTypeSelection::Largest,
            .supportsAddedInputs = false,
            .addedInputType = PlumeTypeId{},
            .supportsStaticResolution = false,
            .numericsCanBeIntegers = true,
            .numericsCanBeFloats = true,
            .showPinNamesInCompactMode = false},
};

static_assert(sizeof(PlumeOpEntries) / sizeof(PlumeOpEntries[0]) == PlumeOpCount,
              "the op table must hold every UE op");

} // namespace

Span<const PlumeOp> PlumeOps() noexcept {
    return Span<const PlumeOp>(PlumeOpEntries);
}

const PlumeOp* FindPlumeOp(StringView name) noexcept {
    for (const PlumeOp& op : PlumeOpEntries) {
        if (op.name == name) {
            return &op;
        }
    }

    return nullptr;
}

} // namespace rocks
