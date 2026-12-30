#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// renderer가 system의 활성 slot 이미터의 고른 판(PlumeSlotEmitterVersionId) renderers 중 하나인가다
// (Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md 9.14.6절 — PUD305). 렌더러
// 정보 포트의 참조 검사(공용 사본 함수 PlumeMakePortObjects)와 편집기
// 피드백(PlumeRendererInfoIssues)이 같은 판정을 쓴다. 따로 패키지인 slot 이미터도 본다(시스템이
// slot emitter로 이미 참조한다).
//
// 사용 예:
//   auto inside = PlumeRendererInSystem(registry, access, system, port.RendererHandle());
//   if (inside && !inside.Value()) { /* RendererOutsideSystem */ }
//
// 오류: system·renderer null InvalidArgument, system이 PlumeSystem이 아님 TypeMismatch, 빌리기 오류
// (NotFound·StaleHandle·Destroyed 등 — 빈 참조 slot 이미터·판은 건너뛴다).
// 스레드: registry 소유 스레드다.
ROCKS_PLUME_API Result<bool> PlumeRendererInSystem(ObjectRegistry& registry,
                                                   const ObjectAccessContext& access,
                                                   ObjectHandle system,
                                                   ObjectHandle renderer) noexcept;

} // namespace rocks
