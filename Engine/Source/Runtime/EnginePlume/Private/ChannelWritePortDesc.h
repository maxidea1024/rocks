#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// ChannelWritePort의 포트 서술이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5절). 함수 테이블과 글은 정적 저장소다(등록이 프로세스
// 끝까지 가리킨다). RegisterEnginePlumePorts가 등록한다.
const PlumePortClassDesc& ChannelWritePortDesc() noexcept;

} // namespace rocks
