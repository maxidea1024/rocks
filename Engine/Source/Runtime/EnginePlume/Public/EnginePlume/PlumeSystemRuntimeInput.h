#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/PlumeSlotRenderers.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeMeshBoundsLookup.h>
#include <Plume/PlumeRenderDefaults.h>

namespace rocks {

class NamePool;
class ObjectRegistry;
class PlumeEmitterVersion;
class PlumeSystem;
struct ObjectAccessContext;

// 공유 실행 데이터를 만들 자산 쪽 입력이다(MakePlumeSystemRuntimeData — Docs/Design/Plume/
// 08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.4·8.22.11절).
// - name: 시스템 객체 이름(경고 문구용 — 공유 값이 복사한다).
// - system: 변환할 시스템 자산이다. 필수다.
// - emitterVersions: system.emitters 차례로 찾은 이미터 판이다(slot의 emitter 안 emitterVersion
//   id, 빈 id면 이미터의 exposedVersion — PlumeSlotEmitterVersionId. 못 찾았으면 nullptr). 수가
//   slot 수이고, 컴파일 결과 이미터 수와 같아야 한다.
// - emitterRenderers: slot마다 풀린 렌더러다(10.12.5절 — 이미터 판 renderers 차례). 수가 slot
//   수여야 한다. 모든 판에 렌더러가 없으면 비워도 된다.
// - renderDefaults: 프로젝트 렌더 기본값이다(설정 로드 전에는 UE 기본값 — PUD202).
// - meshBounds: Mesh 렌더러 경계 서술의 메시 경계 찾기다(10.14.6절 — 메시 원소가 있는 켜진 Mesh
//   렌더러가 있으면 필수, 없으면 InvalidArgument).
// - names: 자산을 읽은 registry의 name pool이다(User 매개변수 이름·타입 원문). 필수다.
// - registry·access: 자산을 읽은 registry와 읽기 문맥이다(Docs/Design/Plume/09-DataPorts/
//   09.10-Pu8dPortRuntime.ko.md 9.10.7절 — 포트 객체로 실행 객체를 만든다). 컴파일 결과에 포트
//   근원이 있으면 필수다(없으면 InvalidArgument).
// - projectSupportLargeWorld·projectLwcTileUpdateMode: 프로젝트 설정 값이다(8.19.2절 — 실효
//   supportLargeWorld는 자산 ∧ 프로젝트, tile 모드는 자산 override가 없을 때 프로젝트 값). 프로젝트
//   설정(11.9절)이 생기기 전에는 기본값(참·Rebase — UE 기본)이다.
//
// 사용 예:
//   const PlumeEmitterVersion* versions[] = {&version};
//   PlumeSystemRuntimeInput input;
//   input.name = "Sparks";
//   input.system = &system;
//   input.emitterVersions = versions;
//   input.names = registry.Names();
//
// 수명: 가리키는 값은 MakePlumeSystemRuntimeData 호출 동안만 유효하면 된다.
struct PlumeSystemRuntimeInput {
    StringView name;
    const PlumeSystem* system = nullptr;
    Span<const PlumeEmitterVersion* const> emitterVersions;
    Span<const PlumeSlotRenderers> emitterRenderers;
    NamePool* names = nullptr;
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    PlumeRenderDefaults renderDefaults;
    const PlumeMeshBoundsLookup* meshBounds = nullptr;
    bool projectSupportLargeWorld = true;
    PlumeLwcTileUpdateMode projectLwcTileUpdateMode = PlumeLwcTileUpdateMode::Rebase;
};

} // namespace rocks
