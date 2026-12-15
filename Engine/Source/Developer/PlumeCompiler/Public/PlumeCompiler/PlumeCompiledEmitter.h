#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeCompiler/PlumeCompiledScript.h>

// 시스템 합성 결과의 이미터 slot 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e2 결과).
// - particleSpawn·particleUpdate: 입자 단계 컴파일 결과다. 비활성 이미터·이미터 검사 오류면 비어
//   있다(succeeded 거짓, 메시지 없음).
// - particleLayout: 입자 데이터셋 layout이다(모은 입자 속성 — 이름 순). 두 스크립트의 layout과
//   같다.
// - trimmedAttributes: 다듬기가 버린 입자 속성 이름이다(이름 순 — PU4e2b).
// - executionState: 인스턴스 layout의 <이름>.ExecutionState(PlumeExecutionState 타입) 번호다.
//   없으면 -1이고 런타임은 Disabled로 본다(EmitterStateNotWritten Warning).
// - spawnInfos: 인스턴스 layout 가운데 이름이 <이름>.로 시작하고 타입이 PlumeSpawnInfo인 변수
//   번호(layout 순서 — 타입이 등록되기 전에는 비어 있다).
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompiledEmitter {
    PlumeCompiledEmitter() noexcept;
    PlumeCompiledEmitter(PlumeCompiledEmitter&& other) noexcept = default;
    PlumeCompiledEmitter& operator=(PlumeCompiledEmitter&& other) noexcept = default;
    PlumeCompiledEmitter(const PlumeCompiledEmitter&) = delete;
    PlumeCompiledEmitter& operator=(const PlumeCompiledEmitter&) = delete;

    Guid id;
    String name;
    bool enabled = false;
    bool persistentIds = false;
    PlumeCompiledScript particleSpawn;
    PlumeCompiledScript particleUpdate;
    PlumeDataSetLayout particleLayout;
    Array<Name> trimmedAttributes;
    int32 executionState = -1;
    Array<int32> spawnInfos;
};

} // namespace rocks
