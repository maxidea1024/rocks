#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 포트 객체 port의 실행 객체를 만든다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.7절). port의 class가 포트 타입 type의 objectType과 같은지 본 뒤 읽기로 빌려
// PlumeDataPort::MakeRuntime을 부른다(source = registry·access). 실행 설정(쿠킹 portObjects·기본
// User 포트)과 효과 컴포넌트 User 포트 override가 같이 쓴다. 로그는 남기지 않는다(부르는 쪽이 자기
// 규칙대로 — 실행 설정은 Error와 실패, 컴포넌트는 Warning과 무시).
//
// 사용 예:
//   auto runtime = PlumeMakePortRuntime(registry, registry.OwnerAccess(), handle, source.type);
//   if (!runtime) { /* class 다름 TypeMismatch 등 */ }
//
// 오류: port가 null InvalidArgument, type이 등록된 포트 타입이 아님 NotFound, class가 다름
// TypeMismatch, AcquireType·Resolve 오류(StaleHandle·Destroyed·WrongThread 등), MakeRuntime 오류.
// 수명: 실행 객체는 객체와 무관하게 산다(부르는 쪽이 쥔다).
// 스레드: registry 소유 스레드다.
ROCKS_PLUME_API Result<UniquePtr<PlumePortRuntime>>
PlumeMakePortRuntime(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle port,
                     PlumeTypeId type) noexcept;

} // namespace rocks
