#pragma once

#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

// CollisionQueryPort의 포트
// 서술이다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.1·9.22.2절).
// 함수 테이블과 글은 정적 저장소다(등록이 프로세스 끝까지 가리킨다). RegisterEnginePlumePorts가
// 등록한다.
const PlumePortClassDesc& CollisionQueryPortDesc() noexcept;

// 채널 enum PlumeCollisionChannel의 값 64개다(9.22.3절 — Rocks CollisionChannel 값·이름, 8–63
// 숨김). RegisterEnginePlumePorts가 서술보다 먼저 등록한다.
Span<const PlumeEnumValue> CollisionQueryChannelValues() noexcept;

} // namespace rocks
