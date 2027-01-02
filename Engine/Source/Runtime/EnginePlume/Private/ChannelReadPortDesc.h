#pragma once

#include <Plume/PlumePortClassDesc.h>

namespace rocks {

// ChannelReadPort의 포트 서술이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.6절). 함수 테이블과 글은 정적 저장소다.
// RegisterEnginePlumePorts가 등록한다.
const PlumePortClassDesc& ChannelReadPortDesc() noexcept;

} // namespace rocks
