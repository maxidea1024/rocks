#pragma once

#include "PlumeParticleReadColumn.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

class PlumeEmitterInstance;

// ParticleRead 포트의 결합 항목이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.4절 — PUD322). InitInstance가 (함수, 속성 값)마다 하나를 풀어 두고, 결합이 그 주소를 VM
// userData로 넘긴다. 부를 때는 이 항목만 읽는다(찾는 일이 없다).
// - function: 서술 함수 번호다(9.16.2절 표의 차례).
// - attribute: specifier 값 사본이다(속성 없는 함수는 빈 글).
// - emitter: 읽는 이미터다. 풀지 못했거나 꺼졌거나 CPU가 아니면 null이다.
// - column: 값 열이다(속성 없는 함수와 풀지 못한 속성은 None).
// - idStart: 원천 `Particles.ID`의 첫 int32 성분(index — acquireTag는 다음 칸)이다. 영속 ID가
//   없으면 −1이다.
// - localSpace: 풀린 slot의 공간이다(꺼진 이미터도 slot의 값, 풀지 못했으면 거짓).
// 수명: 인스턴스 데이터의 entries 배열 원소다. 배열은 초기화에서 자리를 한 번 잡고 늘리지 않으므로
// 주소가 인스턴스 수명 동안 같다.
struct PlumeParticleReadEntry {
    explicit PlumeParticleReadEntry(Allocator& allocator) noexcept : attribute(allocator) {
    }

    uint32 function = 0;
    String attribute;
    const PlumeEmitterInstance* emitter = nullptr;
    PlumeParticleReadColumn column;
    int32 idStart = -1;
    bool localSpace = false;
};

} // namespace rocks
