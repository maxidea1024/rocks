#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// StaticMeshPort의 포트 서술이다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md
// 9.20.3절). 함수 테이블과 글은 정적 저장소다(등록이 프로세스 끝까지 가리킨다).
// RegisterEnginePlumePorts가 등록한다.
const PlumePortClassDesc& StaticMeshPortDesc() noexcept;

} // namespace rocks
