// 배열 포트 열두 종의 GPU 읽기 함수다(Docs/Design/Plume/08-Simulation/
// 08.30-Pu9g3ArrayPortsGpuRead.ko.md 8.30.3절 — UE NiagaraDataInterfaceArrayTemplate.ush). 값은
// CPU 실행 객체(PlumeArrayPortRuntime)가 VM에 내는 bit 그대로다.
//
// 포트 word: 0 원소 수 N, 1 첫 원소의 포트 데이터 번호. 포트 데이터는 원소 N개 뒤에 원소 기본값
// 하나이고 원소마다 성분 C개다(float bit·int bit·bool VM 표현).
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

// Length.
void PlumeArrayPort_Length(uint base, out uint count) {
    count = PlumePortWord(base + 0u);
}

// IsValidIndex: 0 ≤ Index < N.
void PlumeArrayPort_IsValidIndex(uint base, uint index, out uint valid) {
    const int count = asint(PlumePortWord(base + 0u));
    const int at = asint(index);
    valid = PlumeMask(at >= 0 && at < count);
}

// LastIndex: N − 1(빈 배열이면 −1 — CPU와 같다, UE 읽기 템플릿은 0 — PUD494).
void PlumeArrayPort_LastIndex(uint base, out uint index) {
    index = asuint(asint(PlumePortWord(base + 0u)) - 1);
}

// Get이 읽을 원소의 첫 성분 데이터 번호다: clamp(Index, 0, max(N − 1, 0)) — 빈 배열이면 끝에 둔
// 기본값(0번째).
uint PlumeArrayPortElement(uint base, uint index, uint components) {
    const int last = PlumeMaxI(asint(PlumePortWord(base + 0u)) - 1, 0);
    const int at = PlumeMaxI(PlumeMinI(asint(index), last), 0);
    return PlumePortWord(base + 1u) + asuint(at) * components;
}

// Get(float·int·uint8·bool).
void PlumeArrayPort_Get1(uint base, uint index, out uint value0) {
    const uint start = PlumeArrayPortElement(base, index, 1u);
    value0 = PlumePortDatum(start);
}

// Get(vec2·id).
void PlumeArrayPort_Get2(uint base, uint index, out uint value0, out uint value1) {
    const uint start = PlumeArrayPortElement(base, index, 2u);
    value0 = PlumePortDatum(start + 0u);
    value1 = PlumePortDatum(start + 1u);
}

// Get(vec3·position).
void PlumeArrayPort_Get3(uint base, uint index, out uint value0, out uint value1,
                         out uint value2) {
    const uint start = PlumeArrayPortElement(base, index, 3u);
    value0 = PlumePortDatum(start + 0u);
    value1 = PlumePortDatum(start + 1u);
    value2 = PlumePortDatum(start + 2u);
}

// Get(vec4·color·quat).
void PlumeArrayPort_Get4(uint base, uint index, out uint value0, out uint value1,
                         out uint value2, out uint value3) {
    const uint start = PlumeArrayPortElement(base, index, 4u);
    value0 = PlumePortDatum(start + 0u);
    value1 = PlumePortDatum(start + 1u);
    value2 = PlumePortDatum(start + 2u);
    value3 = PlumePortDatum(start + 3u);
}

// Get(matrix — 성분 열여섯, 메모리 차례).
void PlumeArrayPort_Get16(uint base, uint index, out uint value0, out uint value1,
                          out uint value2, out uint value3, out uint value4, out uint value5,
                          out uint value6, out uint value7, out uint value8, out uint value9,
                          out uint value10, out uint value11, out uint value12,
                          out uint value13, out uint value14, out uint value15) {
    const uint start = PlumeArrayPortElement(base, index, 16u);
    value0 = PlumePortDatum(start + 0u);
    value1 = PlumePortDatum(start + 1u);
    value2 = PlumePortDatum(start + 2u);
    value3 = PlumePortDatum(start + 3u);
    value4 = PlumePortDatum(start + 4u);
    value5 = PlumePortDatum(start + 5u);
    value6 = PlumePortDatum(start + 6u);
    value7 = PlumePortDatum(start + 7u);
    value8 = PlumePortDatum(start + 8u);
    value9 = PlumePortDatum(start + 9u);
    value10 = PlumePortDatum(start + 10u);
    value11 = PlumePortDatum(start + 11u);
    value12 = PlumePortDatum(start + 12u);
    value13 = PlumePortDatum(start + 13u);
    value14 = PlumePortDatum(start + 14u);
    value15 = PlumePortDatum(start + 15u);
}
