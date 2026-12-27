#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 제어 매개변수 값의 단위다.
enum class ControlUnit : uint8 {
    None,
    Hertz,
    Decibels
};

ControlUnit ControlUnitOf(audio::ControlParameterKind kind) noexcept;

// 값 뒤에 붙는 기호다("Hz", "dB"). 단위가 없으면 비어 있다.
StringView ControlUnitSymbol(ControlUnit unit) noexcept;

// 정규화 값을 "440 Hz (0.34)"처럼 단위 값과 함께 out 끝에 쓴다(UE Patch 곡선의 판독). parameter가
// null이면 정규화 값만이다. 오류: 유한하지 않은 값 InvalidArgument, 할당 실패.
//
// 사용 예:
//   (void)AppendControlValue(&parameter, 0.5, text);
Result<void> AppendControlValue(const audio::ControlParameterValues* parameter, double normalized,
                                String& out) noexcept;

} // namespace rocks::editor
