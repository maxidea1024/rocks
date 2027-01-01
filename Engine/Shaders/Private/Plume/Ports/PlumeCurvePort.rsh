// 커브 포트 다섯의 GPU 함수다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md
// 8.28.4절). CPU PlumeSampleCurveLut(PlumeCurveLutBake.cpp)의 연산 차례를 그대로 옮긴다 —
// min·max는 VM과 같은 PlumeMinF·PlumeMaxF(NaN이면 둘째 값)라 NaN X는 마지막 표본이다.
//
// 포트 word: 0 minTime, 1 invTimeRange, 2 samplesMinusOne(모두 float bit), 3 LUT 첫 값의 포트
// 데이터 번호. LUT는 표본마다 성분을 차례로 이은 float bit다.
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

// 성분 components개 LUT에서 X의 두 표본 번호(성분 0 자리)와 비율을 구한다.
void PlumeCurvePortLocate(uint base, uint components, uint x, out uint first, out uint second,
                          out float alpha) {
    const float minTime = asfloat(PlumePortWord(base + 0u));
    const float invTimeRange = asfloat(PlumePortWord(base + 1u));
    const float samplesMinusOne = asfloat(PlumePortWord(base + 2u));
    const uint lutStart = PlumePortWord(base + 3u);
    precise const float shifted = asfloat(x) - minTime;
    precise const float normalized = shifted * invTimeRange;
    precise const float scaled = normalized * samplesMinusOne;
    const float remapped = PlumeMaxF(PlumeMinF(scaled, samplesMinusOne), 0.0f);
    const float previous = PlumeTruncF(remapped);
    precise const float raised = previous + 1.0f;
    const float next = PlumeSelectF(PlumeMask(previous < samplesMinusOne), raised, previous);
    precise const float fraction = remapped - previous;
    alpha = fraction;
    const float componentsFloat = (float)components;
    precise const float firstScaled = previous * componentsFloat;
    precise const float secondScaled = next * componentsFloat;
    first = lutStart + asuint(PlumeFloatToInt(firstScaled));
    second = lutStart + asuint(PlumeFloatToInt(secondScaled));
}

// UE FMath::Lerp: A + Alpha × (B − A).
uint PlumeCurvePortLerp(uint first, uint second, float alpha) {
    const float a = asfloat(PlumePortDatum(first));
    const float b = asfloat(PlumePortDatum(second));
    precise const float difference = b - a;
    precise const float scaled = alpha * difference;
    precise const float result = a + scaled;
    return asuint(result);
}

// SampleCurve(CurvePort).
void PlumeCurvePort_Sample1(uint base, uint x, out uint value0) {
    uint first;
    uint second;
    float alpha;
    PlumeCurvePortLocate(base, 1u, x, first, second, alpha);
    value0 = PlumeCurvePortLerp(first, second, alpha);
}

// SampleVector2DCurve(Vector2CurvePort).
void PlumeCurvePort_Sample2(uint base, uint x, out uint value0, out uint value1) {
    uint first;
    uint second;
    float alpha;
    PlumeCurvePortLocate(base, 2u, x, first, second, alpha);
    value0 = PlumeCurvePortLerp(first, second, alpha);
    value1 = PlumeCurvePortLerp(first + 1u, second + 1u, alpha);
}

// SampleVectorCurve(VectorCurvePort).
void PlumeCurvePort_Sample3(uint base, uint x, out uint value0, out uint value1,
                            out uint value2) {
    uint first;
    uint second;
    float alpha;
    PlumeCurvePortLocate(base, 3u, x, first, second, alpha);
    value0 = PlumeCurvePortLerp(first, second, alpha);
    value1 = PlumeCurvePortLerp(first + 1u, second + 1u, alpha);
    value2 = PlumeCurvePortLerp(first + 2u, second + 2u, alpha);
}

// SampleColorCurve(Vector4CurvePort·ColorCurvePort).
void PlumeCurvePort_Sample4(uint base, uint x, out uint value0, out uint value1,
                            out uint value2, out uint value3) {
    uint first;
    uint second;
    float alpha;
    PlumeCurvePortLocate(base, 4u, x, first, second, alpha);
    value0 = PlumeCurvePortLerp(first, second, alpha);
    value1 = PlumeCurvePortLerp(first + 1u, second + 1u, alpha);
    value2 = PlumeCurvePortLerp(first + 2u, second + 2u, alpha);
    value3 = PlumeCurvePortLerp(first + 3u, second + 3u, alpha);
}
