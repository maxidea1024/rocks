#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// MousePositionPort 서술이다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.4절 "서술" — 모듈 정적 저장소). 등록과 시험이 같이 쓴다(시험 때문에 export — Modular 링크).
ROCKS_PLUMEMOUSEPOSITIONSAMPLE_API const PlumePortClassDesc& MousePositionPortDesc() noexcept;

} // namespace rocks
