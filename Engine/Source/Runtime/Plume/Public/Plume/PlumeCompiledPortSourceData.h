#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeTypeId.h>

// 시스템 컴파일 결과의 포트 근원 하나다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md
// 9.9.2·9.9.4절 — 형식 구역 PortSources, UE ResolveDIs가 정한 DI 객체 하나). 포트 원소의
// source가 이 테이블의 번호이고, 같은 번호의 원소는 실행 때 같은 객체·인스턴스 데이터를 쓴다(PU8d).
// - kind: User(User 매개변수 선언) 또는 Object(origin 원소의 그래프 기본값 객체)다.
// - type: 포트 타입(PlumePortRegistry에 등록된 concrete 타입)이다.
// - name: User면 선언 이름, Object면 origin 원소의 첫 mapWrites 이름(없으면 빈 글)이다.
// - script·element: Object면 origin 원소의 형식 스크립트 번호(ParameterLayouts 차례)와 그
//   스크립트의 원소 번호, User면 -1이다.
//
// 사용 예:
//   const PlumeCompiledPortSourceData& source = data.portSources[port.source];
//   if (source.kind == PlumePortSourceKind::User) { /* source.name 매개변수 객체 */ }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte나 이름 pool의 사본이다.
namespace rocks {

struct PlumeCompiledPortSourceData {
    explicit PlumeCompiledPortSourceData(Allocator& allocator) noexcept : name(allocator) {
    }

    PlumePortSourceKind kind = PlumePortSourceKind::Object;
    PlumeTypeId type;
    String name;
    int32 script = -1;
    int32 element = -1;
};

} // namespace rocks
