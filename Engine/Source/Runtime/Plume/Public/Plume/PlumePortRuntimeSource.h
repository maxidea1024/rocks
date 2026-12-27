#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
class PlumeMeshBoundsLookup;
struct ObjectAccessContext;

// 포트 객체에서 실행 객체를 만들 때의 읽기 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절 — PlumeDataPort::MakeRuntime). 객체 참조 칸을 따라가야 하는
// 포트(렌더러 정보 포트 — 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.3절)가 쓴다. 값 칸만 있는 포트는
// 보지 않는다.
// - registry·access: 포트 객체를 빌려 읽은 Registry와 그 접근 문맥. 시험·도구가 객체 없이 실행
//   객체를 만들 때는 둘 다 null일 수 있다(참조를 따라가야 하는 포트는 이때 InvalidArgument).
// - meshBounds: 메시 경계 찾기(렌더러 경계와 같은 것 — 10.14.6절). null이면 메시 경계가 필요한
//   포트는 InvalidArgument다.
// - warnedMeshes: 경계를 얻지 못한 메시 경고를 한 번만 내려고 경고한 메시를 모으는 자리다(실행 설정
//   읽기 하나가 포트 실행 객체를 모두 만드는 동안 하나를 넘긴다). null이면 원소마다 경고한다.
// - label: 경고 글의 포트 이름이다(실행 설정 읽기는 "{시스템} port {근원 번호}").
//
// 사용 예:
//   PlumePortRuntimeSource source;
//   source.registry = &registry;
//   source.access = &access;
//   source.meshBounds = &lookup;
//   auto runtime = port.MakeRuntime(source);
//
// 수명: 값 타입이고 MakeRuntime 동안만 유효하다(가리키는 것을 보관하지 않는다).
struct PlumePortRuntimeSource {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    const PlumeMeshBoundsLookup* meshBounds = nullptr;
    Array<ObjectHandle>* warnedMeshes = nullptr;
    StringView label;
};

} // namespace rocks
