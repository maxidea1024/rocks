#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 포트 GPU 함수 하나다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.1절).
// 포트 서술의 같은 이름 함수(targets에 Gpu)를 include 안 HLSL 함수 hlsl로 부른다. HLSL 함수는
// void <hlsl>(uint base, uint 입력…, out uint 출력…) 꼴이고 값은 32 bit uint bit다. 판은 그
// 포트 함수의 판 하나다(판이 오르면 HLSL 함수를 함께 고친다).
// - name: 포트 함수 이름(PlumePortFunction::name과 같음).
// - hlsl: include 안 HLSL 함수 이름(비지 않음, <포트 class 이름>_<함수> 꼴). 다른 include를 쓰는
//   서술과 겹치면 등록이 막는다.
//
// 사용 예:
//   constexpr PlumePortGpuFunction functions[] = {{"SampleCurve", "PlumeCurvePort_Sample1"}};
//
// 수명: 글은 정적 수명이다(서술과 같다).
struct PlumePortGpuFunction {
    StringView name;
    StringView hlsl;
};

} // namespace rocks
