#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

// 즉시 상수를 굽는 값 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절 요청
// rapidIterationValues, UE OverrideModuleConstants). rapidIteration이 거짓인 컴파일(쿠킹)에서
// 이름과 타입이 같은 즉시 상수 읽기가 이 값의 상수가 된다.
// - name: 즉시 상수 이름(예: "Constants.Fountain.Gravity.Acceleration").
// - value: 타입 layout 값 byte(5.8절). position은 시뮬레이션 공간 float3 12 byte다 — 자산
//   매개변수의 double 값은 부르는 쪽이 float로 바꿔 넣는다. 크기가 다르면 InvalidPinValue다.
//
// 사용 예:
//   const PlumeCompileConstant baked[] = {{"Constants.Fountain.Gravity.Acceleration",
//                                          PlumeTypes::Vec3, accelerationBytes.View()}};
//   request.rapidIteration = false;
//   request.rapidIterationValues = baked;
//
// 수명: name·value는 CompilePlumeScript 호출 동안 살아 있다.
namespace rocks {

struct PlumeCompileConstant {
    StringView name;
    PlumeTypeId type;
    Span<const uint8> value;
};

} // namespace rocks
