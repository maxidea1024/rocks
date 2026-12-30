#pragma once

#include <Base/Types.h>

namespace rocks {

// ParticleRead 결합 항목이 읽는 값 열의 종류다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.4절).
// - None: 읽을 열이 없다(속성 없는 함수, 풀지 못한 속성 — 늘 기본값).
// - Float: float 열이다.
// - Half: half 열이다(binary16 — 읽을 때 float로 바꾼다).
// - Int32: int32 열이다(int·bool·id).
enum class PlumeParticleReadColumnKind : uint8 {
    None = 0,
    Float = 1,
    Half = 2,
    Int32 = 3,
};

} // namespace rocks
