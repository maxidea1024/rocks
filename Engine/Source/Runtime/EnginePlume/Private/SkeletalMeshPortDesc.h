#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// SkeletalMeshPort의 포트 서술이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.3절). 함수 테이블과 글은 정적 저장소다(등록이 프로세스 끝까지 가리킨다).
// RegisterEnginePlumePorts가 등록한다.
const PlumePortClassDesc& SkeletalMeshPortDesc() noexcept;

} // namespace rocks
