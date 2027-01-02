#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 입자 영속 ID다(UE FNiagaraID — Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md
// 9.13.1절). index는 ID 테이블 자리, acquireTag는 그 자리를 얻은 차례다. 기본 (-1, -1)은 ID
// 없음이다. Plume 타입 "id"(int 두 성분 — index, acquireTag)와 같은 배치다.
//
// 사용 예:
//   PlumeParticleId id;           // (-1, -1)
//   id.index = 3; id.acquireTag = 12;
// Sparks가 효과 채널 id 값을 읽고 쓴다(12.14.9절).
ROCKS_STRUCT(ScriptType)
struct PlumeParticleId {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ScriptWritable) int32 index = -1;
    ROCKS_PROPERTY(ScriptWritable) int32 acquireTag = -1;
};

} // namespace rocks
