#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PlumeCook/PlumePortMissingEmitter.h>

namespace rocks {

// PlumeCollectPortEmitterDependencies의 결과다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.8절).
// - emitters: compiled.emitters 차례다. 이미터마다 입자 생성·갱신 포트가 읽는 다른 이미터의 slot
//   id(근원 차례, 중복·자기 제외)다. 비활성 slot은 빈 목록이다.
// - missing: slot에 없는 이름이다(이미터 차례, 그 안 근원 차례 — 이미터마다 같은 이름은 한 번).
// - attributeReads: compiled.emitters 차례다. 참이면 어떤 스크립트의 포트가 그 이미터의 입자 속성을
//   읽는다(PlumeDataPort::ReadsEmitterAttributes — 09.16-Pu8f5ParticleRead.ko.md 9.16.6절).
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
struct PlumePortEmitterDependencies {
    explicit PlumePortEmitterDependencies(Allocator& allocator) noexcept
        : emitters(allocator), missing(allocator), attributeReads(allocator) {
    }

    Array<Array<Guid>> emitters;
    Array<PlumePortMissingEmitter> missing;
    Array<bool> attributeReads;
};

} // namespace rocks
