#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// DebugDrawPort의 포트 서술이다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md
// 9.19.1·9.19.2절). 함수 테이블과 글은 정적 저장소다(등록이 프로세스 끝까지 가리킨다).
// RegisterEnginePlumePorts가 등록한다.
const PlumePortClassDesc& DebugDrawPortDesc() noexcept;

} // namespace rocks
