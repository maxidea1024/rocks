#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeDirectDispatchElementType.h>
#include <Plume/PlumeGpuDispatchType.h>
#include <Plume/PlumeIterationSource.h>
#include <Plume/PlumeSimStageExecuteBehavior.h>

// 켜진 시뮬레이션 단계 하나의 컴파일 결과 정보다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.6·8.32.8절 — UE FSimulationStageMetaData 계산). 시스템
// 합성이 단계 스크립트가 성공한 GPU 이미터에 채운다.
// - id·name·source·executeBehavior: 단계 값 그대로다.
// - dispatchType·elementType·threadX·threadY·threadZ: dispatch 값이다(8.32.8절 — Particles는 OneD
//   64·1·1, DirectSet은 directDispatchType·directDispatchElementType과 override(static 값을 푼 수)
//   또는 차원 기본 64·1·1·8·8·1·4·4·4).
// - writesParticles: 입자 속성을 쓰거나 남김 mask를 쓴다.
// - writesAlive: 남김 mask(DataInstance.Alive)를 쓴다(입자를 죽일 수 있다).
// - partialParticleUpdate: !disablePartialParticleUpdate && writesParticles && !writesAlive이고
//   이 이미터 입자를 포트가 읽지 않는다(PUD506).
// - setAttributes: 부분 쓰기일 때 쓰는 입자 layout 변수 번호(오름차순 — 아니면 비어 있다).
// - stateIteration·stateComponent·stateMin·stateMax: 상태 반복이면 그 int 속성의 int 성분 번호와
//   닫힌 범위다(아니면 거짓·−1·0·0).
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). name은 요청 등록표 pool의 이름이다.
namespace rocks {

struct PlumeCompiledSimStageInfo {
    explicit PlumeCompiledSimStageInfo(Allocator& allocator) noexcept : setAttributes(allocator) {
    }

    Guid id;
    Name name;
    PlumeIterationSource source = PlumeIterationSource::Particles;
    PlumeSimStageExecuteBehavior executeBehavior = PlumeSimStageExecuteBehavior::Always;
    PlumeGpuDispatchType dispatchType = PlumeGpuDispatchType::OneD;
    PlumeDirectDispatchElementType elementType = PlumeDirectDispatchElementType::NumThreads;
    uint32 threadX = 64;
    uint32 threadY = 1;
    uint32 threadZ = 1;
    bool writesParticles = false;
    bool writesAlive = false;
    bool partialParticleUpdate = false;
    bool stateIteration = false;
    int32 stateComponent = -1;
    int32 stateMin = 0;
    int32 stateMax = 0;
    Array<uint16> setAttributes;
};

} // namespace rocks
