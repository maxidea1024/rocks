#pragma once

#include "PlumeParticleReadColumnKind.h"

#include <Base/Types.h>

namespace rocks {

// ParticleRead 결합 항목의 값 열이다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.4절). start는 그 종류 열에서 첫 성분 번호다(layout 변수의 floatStart·halfStart·
// int32Start). kind가 None이면 start는 쓰지 않는다.
struct PlumeParticleReadColumn {
    PlumeParticleReadColumnKind kind = PlumeParticleReadColumnKind::None;
    uint32 start = 0;
};

} // namespace rocks
