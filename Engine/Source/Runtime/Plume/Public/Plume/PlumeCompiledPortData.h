#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Plume/PlumeCompiledPortKind.h>
#include <Plume/PlumePortOwnerKind.h>
#include <Plume/PlumeTypeId.h>

// 읽은 시스템 컴파일 결과의 포트 원소 하나다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.8절 — 형식 구역 PortBindings, UE
// FNiagaraScriptDataInterfaceCompileInfo). 스크립트의 원소 번호가 그 스크립트 IR 외부 함수
// 선언의 portSlot이고, 실행 결합(PU8d)이 번호로 인스턴스 데이터를 묶는다.
// - name: 스크립트 안 고유 이름(대소문자 무시)이다. 진단·편집기 표시의 열쇠다.
// - type: 포트 타입(PlumePortRegistry에 등록된 concrete 타입)이다.
// - kind: Node(그래프 Input의 기본 포트 객체)·Parameter(외부 이름)다.
// - owner: 합성 뒤 owner다. Node는 System·Emitter·Script, Parameter는 None이다.
// - emitter: owner Emitter면 이미터 slot 번호, 아니면 -1이다.
// - script·scriptVersion: owner Script면 호출 스크립트와 해석기가 푼 판, 아니면 빈 값이다.
// - node: Node 근원 Input 노드 id(Parameter는 빈 값)다.
// - mapRead: Parameter가 읽은 이름(Node는 빈 글)이다.
// - mapWrites: 시스템 스크립트가 주 이름공간에 이 값을 쓴 이름(처음 쓴 차례)이다.
// - sourceEmitter: 원소를 만든 틀의 이미터 이름(없으면 빈 글)이다.
// - source: 시스템 portSources 번호다(근원 풀이 — Docs/Design/Plume/09-DataPorts/
//   09.9-Pu8cPortCook.ko.md 9.9.2절). 같은 번호의 원소는 같은 객체를 쓴다.
//
// 사용 예:
//   for (const PlumeCompiledPortData& port : data.systemUpdate.ports) {
//       if (port.kind == PlumeCompiledPortKind::Parameter) { /* port.mapRead로 객체를 찾는다 */ }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). 글은 형식 byte의 사본이다.
namespace rocks {

struct PlumeCompiledPortData {
    explicit PlumeCompiledPortData(Allocator& allocator) noexcept
        : name(allocator), mapRead(allocator), mapWrites(allocator), sourceEmitter(allocator) {
    }

    String name;
    PlumeTypeId type;
    PlumeCompiledPortKind kind = PlumeCompiledPortKind::Node;
    PlumePortOwnerKind owner = PlumePortOwnerKind::None;
    int32 emitter = -1;
    AssetId script;
    Guid scriptVersion;
    Guid node;
    String mapRead;
    Array<String> mapWrites;
    String sourceEmitter;
    uint32 source = 0;
};

} // namespace rocks
