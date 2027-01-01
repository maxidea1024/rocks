#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeSchema/PlumeGraphPin.h>

namespace rocks {

class NamePool;

// 그래프 조립이 만드는 핀 하나의 서술이다(PlumeGraphBuilder — Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절 PUD452). 이름과 타입은 Plume 핀 이름·타입 이름
// (`float`·`vec3`·`parameterMap` 등)이고 조립이 이름 pool에 넣는다. 문자열은 빌림이다(부르는
// 동안만 산다).
//
// 사용 예:
//   const PlumeGraphPinSpec pins[] = {{"Particles.Color", "color"}, {"Use Probability", "bool",
//   true}};
struct PlumeGraphPinSpec {
    StringView name;
    StringView type;
    // static 핀인가(컴파일 때 값이 정해지는 핀 — 6.12.7절).
    bool isStatic = false;
};

// 핀 서술 pins를 Plume 핀으로 바꿔 out 끝에 더한다(이름·타입은 names에 넣는다). 오류: 이름
// pool·배열 할당 실패. 실패하면 그때까지 더한 핀은 남는다.
//
// 사용 예:
//   const PlumeGraphPinSpec pins[] = {{"Source", "parameterMap"}};
//   (void)AppendPlumeGraphPins(names, properties.inputs, Span<const PlumeGraphPinSpec>(pins));
ROCKS_PLUMETOOLS_API Result<void> AppendPlumeGraphPins(NamePool& names, Array<PlumeGraphPin>& out,
                                                       Span<const PlumeGraphPinSpec> pins) noexcept;

} // namespace rocks
