#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeDataSetLayout.h>

// 읽은 컴파일 결과의 이미터 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e3 EmitterScripts·ParticleLayouts 구역). 시스템 slot 순서다.
// - enabled가 거짓이면 스크립트 둘과 particleLayout이 비어 있다.
// - particleLayout: 입자 데이터셋 배치(저장 타입 — 압축 속성은 half)다. 영속 ID 표지는
//   persistentIds와 같다.
// - executionState·spawnInfos: 인스턴스 layout(PlumeCompiledSystemData::instanceLayout)의 변수
//   번호다(실행 상태 열·생성 정보 열).
//
// 사용 예:
//   for (const PlumeCompiledEmitterData& emitter : data.emitters) {
//       if (emitter.enabled) { Allocate(emitter.particleLayout); }
//   }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
namespace rocks {

struct ROCKS_PLUME_API PlumeCompiledEmitterData {
    PlumeCompiledEmitterData() noexcept;
    PlumeCompiledEmitterData(PlumeCompiledEmitterData&& other) noexcept = default;
    PlumeCompiledEmitterData& operator=(PlumeCompiledEmitterData&& other) noexcept = default;
    PlumeCompiledEmitterData(const PlumeCompiledEmitterData&) = delete;
    PlumeCompiledEmitterData& operator=(const PlumeCompiledEmitterData&) = delete;

    Guid id;
    String name;
    bool enabled = false;
    bool persistentIds = false;
    PlumeCompiledScriptData particleSpawn;
    PlumeCompiledScriptData particleUpdate;
    PlumeDataSetLayout particleLayout;
    int32 executionState = -1;
    Array<int32> spawnInfos;
};

} // namespace rocks
