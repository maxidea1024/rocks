#pragma once

#include <Base/Types.h>

namespace rocks {

// 입자 행 자원 칸 하나의 상태다(Docs/Design/Plume 10.18.3절 — 메시 section 머티리얼과 같은 판정).
enum class ParticleResourceState : uint8 {
    // 아직 보낼 수 없다(머티리얼·셰이더·추가 packet을 기다린다). 그 칸을 쓰는 묶음을 내지 않는다.
    Pending,
    // 쓸 수 있다. null 참조(머티리얼 없음)도 Ready다.
    Ready,
    // 요청이나 준비가 실패했다. null 머티리얼(엔진 기본)로 그린다 — 장면이 칸마다 Warning 한 번을
    // 낸다.
    Failed
};

} // namespace rocks
