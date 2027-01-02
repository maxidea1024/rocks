#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumePortCookCall.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 쿠킹이 이미 연 포트 로드 의존에서 reference가 가리키는 객체를 찾는다(Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.4절). 없거나 열지 않은 참조면 null이다. user는
// 문맥의 findUser다.
using PlumePortCookFindFunction = ObjectHandle (*)(void* user,
                                                   const SoftObjectRef<Object>& reference) noexcept;

// 포트 쿠킹 검사의 문맥이다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.9절 — PUD600). 시스템 쿠킹이 근원마다 만든다.
// - registry·access: 포트·에셋 객체를 빌리는 곳이다(읽기만).
// - port·portName: 검사할 근원의 포트 객체와 이름(User 선언 이름이나 origin 원소 이름)이다.
// - calls: 그 근원을 부르는 호출이다(스크립트 차례, 없을 수 있다).
// - sources: 같은 시스템의 모든 근원 포트 객체다(근원 차례 — 빈 handle 있음, port도 든다).
// - find·findUser: 연 로드 의존 찾기다. 포트 객체를 빌린 채로 부르지 않는다(쿠킹 opener 계약).
//
// 사용 예(검사 함수):
//   SoftObjectRef<Object> reference = ...;  // 포트 객체에서 복사하고 빌림을 푼 뒤
//   const ObjectHandle asset = context.find(context.findUser, reference);
//
// 수명: 부르는 동안 모든 참조가 살아 있다.
struct PlumePortCookCheckContext {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle port;
    StringView portName;
    Span<const PlumePortCookCall> calls;
    Span<const ObjectHandle> sources;
    PlumePortCookFindFunction find = nullptr;
    void* findUser = nullptr;
};

} // namespace rocks
