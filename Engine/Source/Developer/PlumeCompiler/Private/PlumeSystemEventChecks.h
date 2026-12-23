#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 이벤트 처리기 요청 검사다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md
// 8.21.2절 — 합성 앞, 활성 이미터만). 생성기를 알아야 하는 EventNotFound·layout 검사는 번역 뒤
// (PU5g2)에 한다.
namespace rocks::detail {

// request.emitters[emitterIndex](활성)의 처리기마다 차례로:
// - id가 빈 값이거나 앞 처리기와 겹침 → InvalidNodeProperties(subject 처리기 id — 이 처리기의
//   나머지 검사는 건너뛴다).
// - output이 그래프에 없거나 꺼졌거나 Plume.Output이 아니거나 역할이 ParticleEvent가 아니거나
//   stageId가 id와 다름 → OutputNodeMissing, 출력 노드 property를 읽지 못함(손상) →
//   InvalidNodeProperties(subject 처리기 id).
// - mode가 enum 밖이거나 spawnNumber·maxEventsPerFrame·minSpawnNumber 음수 →
//   InvalidNodeProperties(subject 처리기 id).
// - SingleParticle → UnsupportedFeature(subject "SingleParticle").
// - sourceEmitterId가 빈 값이 아닌데 emitters에 없음 → EmitterNotFound(subject 원천 id).
// - 원천이 비활성 → Warning EventSourceDisabled(subject 처리기 id — 컴파일은 계속한다).
// Gpu 이미터는 이미터 검사가 이미 UnsupportedTarget을 낸다(PU9 전). 메시지는 role SystemSpawn,
// emitter는 그 이미터 id다. Error가 있으면 valid가 거짓이 된다(참으로 되돌리지 않는다).
// 오류: OutOfMemory.
Result<void> PlumeCheckEventHandlers(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                     PlumeCompiledSystem& result, bool& valid) noexcept;

} // namespace rocks::detail
