#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 포트가 입자 속성을 읽는 이미터다(UE HasInternalAttributeReads — Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.6절). 쿠킹이 PlumeDataPort::ReadsEmitterAttributes로 받아
// 그 이미터의 속성 다듬기를 막는다.
// - owner: 포트를 쓰는 이미터 자신의 속성을 읽는다(Self 결합).
// - emitters: 읽는 다른 이미터의 slot 이름이다(Other 결합 — 찾을 때 ASCII 대소문자 무시).
//
// 사용 예:
//   PlumePortAttributeReads reads(allocator);
//   if (port.ReadsEmitterAttributes(reads) && reads.owner) { ... }
//
// 수명: 값 타입이다. 쿠킹 안에서만 쓰고 저장하지 않는다(리플렉션 대상 아님).
struct PlumePortAttributeReads {
    explicit PlumePortAttributeReads(Allocator& allocator) noexcept : emitters(allocator) {
    }

    bool owner = false;
    Array<String> emitters;
};

} // namespace rocks
