#pragma once

#include <Core/Result.h>
#include <NetSocket/NetSimulation.h>
#include <NetTransport/NetEndpoint.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 전송 계층의 CVar다(Docs/Design/GameNetworking 3.9·3.12·10.9·10.10절). 소켓과 연결은 CVar를 모르고
// 구조체로 설정을 받는다. 끝점의 소유자가 여기서 값을 옮겨 넣는다.
//
// 사용 예:
//   NetEndpointDesc desc;
//   ApplyNetTransportSettings(desc);          // net.conn.*, net.handshake.*, net.socket.* …
//   desc.serverKey = Move(key);
//   auto ready = endpoint.TryInitialize(Move(desc), session);
namespace rocks::net {

// 모듈 RegisterSettings가 부른다. 설정 문맥을 직접 만드는 시험도 부른다. 같은 문맥에 다시 불러도
// 된다.
ROCKS_NETTRANSPORT_API Result<void>
RegisterNetTransportSettings(config::ConfigContext& context) noexcept;

// 지금 CVar 값을 desc에 넣는다(serverKey와 소켓 주소는 건드리지 않는다). 이미 만든 끝점에는
// 영향이 없다. serverKey가 있으면 서버의 값이고 수신 lane을 쓴다. 메모리 망을 쓰는 서버는 부른 뒤에
// receiveMode를 Inline으로 되돌린다. 설정 문맥이 묶인 스레드에서만 부른다(아니면 Fatal — CVar::Get
// 계약).
ROCKS_NETTRANSPORT_API void ApplyNetTransportSettings(NetEndpointDesc& desc) noexcept;

// net.sim.*가 말하는 망 조건이다. preset이 있으면 거기서 시작하고, 기본값이 아닌 항목이 덮는다.
// 배포 빌드에서는 언제나 아무것도 하지 않는 조건이다(치트 변수다). 부르는 조건은 위와 같다.
ROCKS_NETTRANSPORT_API NetSimulationConditions NetSimulationSetting() noexcept;

// net.sim.seed다.
ROCKS_NETTRANSPORT_API uint64 NetSimulationSeedSetting() noexcept;

// net.capture.ring_bytes다. 진단이 실행 중에 캡처를 켤 때도 쓴다.
ROCKS_NETTRANSPORT_API usize NetCaptureRingBytesSetting() noexcept;

// net.capture.notes다. 호스트가 송신마다 NetEndpoint::SetCaptureNotes에 넣는다.
ROCKS_NETTRANSPORT_API bool NetCaptureNotesSetting() noexcept;

} // namespace rocks::net
