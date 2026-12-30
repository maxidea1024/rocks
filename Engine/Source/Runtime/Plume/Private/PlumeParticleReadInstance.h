#pragma once

#include "PlumeParticleReadEntry.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// ParticleRead 포트의 인스턴스 데이터다(Docs/Design/Plume/09-DataPorts/
// 09.16-Pu8f5ParticleRead.ko.md 9.16.4절 — 서술 instanceDataSize). InitInstance가 묶음의 블록에
// 만들고 DestroyInstance가 없앤다. entries는 결합 항목 배열이다(항목 0개면 잡지 않는다).
struct PlumeParticleReadInstance {
    explicit PlumeParticleReadInstance(Allocator& allocator) noexcept : entries(allocator) {
    }

    Array<PlumeParticleReadEntry> entries;
};

static_assert(alignof(PlumeParticleReadInstance) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
