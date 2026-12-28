#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <Plume/PlumeCompiledPortKind.h>
#include <Plume/PlumePortOwnerKind.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 하나의 포트 테이블 원소다(Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.3절, UE FNiagaraScriptDataInterfaceCompileInfo). 원소 번호가 IR
// 외부 함수 선언의 portSlot이고, 실행 결합(PU8d)이 번호로 인스턴스 데이터를 묶는다.
// - name: 테이블 안 고유(대소문자 무시)다. Node는 Input 이름(이미터 틀이면 <이미터>. 접두),
//   Parameter는 mapRead다. 근원이 다른 같은 이름은 #2·#3…을 붙인다(PUD251). 진단·편집기 표시의
//   열쇠다.
// - type: 포트 타입(PlumePortRegistry에 등록한 concrete 타입)이다.
// - owner·script·scriptVersion·emitter: Node 근원 노드를 가진 문서다(PlumePortOwnerKind). owner
//   Script면 script와 해석기가 푼 판(PlumeResolvedScript::version), StageEmitter면 요청 emitters
//   번호, Emitter면 이미터 slot 번호다. 쓰지 않는 칸은 빈 값·-1이다.
// - node: Node 근원 Input 노드 id다(Parameter는 빈 값).
// - mapRead: Parameter가 읽은 이름(별칭을 푼 이름 — UE RegisteredParameterMapRead)이다.
// - mapWrites: 인스턴스 스크립트가 주 이름공간(System.·이미터 이름)에 이 값을 쓴 이름이다(처음
//   쓴 차례, 겹침 없음 — PUD253).
// - sourceEmitter: 원소를 만든 틀의 이미터 이름이다(UE SourceEmitterName, 없으면 None).
// - source: 시스템 합성의 근원 풀이가 정한 portSources 번호다(Docs/Design/Plume/09-DataPorts/
//   09.9-Pu8cPortCook.ko.md 9.9.2절 — 스크립트 컴파일 결과는 0).
//
// 사용 예:
//   for (usize slot = 0; slot < compiled.ports.Size(); ++slot) {
//       const PlumeCompiledPort& port = compiled.ports[slot];
//       // port.kind == PlumeCompiledPortKind::Parameter면 port.mapRead 이름으로 객체를 찾는다.
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 배열은 만든 allocator의 것). Name은 요청
// 등록표 pool의 이름이다.
namespace rocks {

struct PlumeCompiledPort {
    explicit PlumeCompiledPort(Allocator& allocator) noexcept : mapWrites(allocator) {
    }

    Name name;
    PlumeTypeId type;
    PlumeCompiledPortKind kind = PlumeCompiledPortKind::Node;
    PlumePortOwnerKind owner = PlumePortOwnerKind::None;
    AssetId script;
    Guid scriptVersion;
    int32 emitter = -1;
    Guid node;
    Name mapRead;
    Array<Name> mapWrites;
    Name sourceEmitter;
    uint32 source = 0;
};

} // namespace rocks
