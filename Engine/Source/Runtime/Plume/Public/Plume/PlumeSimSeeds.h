#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Plume/PlumeSystemSimSettings.h>

namespace rocks {

// 시뮬레이션 시드 규칙이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.4절,
// PUD134·PUD135). UE가 FMath::Rand를 쓰는 자리는 호스트 난수 stream(RandomStream(seed, 0))으로
// 바꾸고, VM random 실행 seed는 Mix 사슬로 만든다.

// 시스템 스크립트 실행 번호다(VM seed의 마지막 섞기 값).
inline constexpr uint32 PlumeSystemRunSpawn = 1;
inline constexpr uint32 PlumeSystemRunUpdate = 2;
inline constexpr uint32 PlumeSystemRunShortUpdate = 3;

// 입자 갱신 실행 번호다. 입자 생성 실행은 그 생성 정보 차례 + 1이다(PlumeParticleSpawnRun).
inline constexpr uint32 PlumeParticleRunUpdate = 0;

// 포트 생성 실행 번호의 구별 상수다('PSPN' — 12.15.7절).
inline constexpr uint32 PlumePortSpawnRunTag = 0x5053504Eu;

// 이벤트 생성 수 해시의 구별 상수다('EVNT' — 08.21.5절 PUD158).
inline constexpr uint32 PlumeEventSpawnNumberTag = 0x45564E54u;

// 호스트 난수 stream의 stream 번호다(호스트 설정 seed와 함께 RandomStream을 만든다).
inline constexpr uint64 PlumeHostRandomStream = 0;

// 호스트 난수 값 하나다: NextUInt32() & 0x7FFFFFFF(UE FMath::Rand처럼 음이 아닌 int32).
//
// 사용 예:
//   RandomStream stream(7, PlumeHostRandomStream);
//   const int32 value = PlumeHostRandom(stream);
ROCKS_PLUME_API int32 PlumeHostRandom(RandomStream& stream) noexcept;

// VM seed 섞기 Mix(a, b) = PlumeVmHash(a ⊕ PlumeVmHash(b))다.
ROCKS_PLUME_API uint32 PlumeSeedMix(uint32 a, uint32 b) noexcept;

// 시드 + offset(int32 wrap)이다. Engine.System.RandomSeed·이미터 시드가 쓴다.
ROCKS_PLUME_API int32 PlumeSeedWithOffset(int32 seed, int32 offset) noexcept;

// 시스템 스크립트 VM seed = Mix(묶음 tick 수, 실행 번호)다(PlumeSystemRun* 중 하나).
ROCKS_PLUME_API uint32 PlumeSystemRunSeed(uint32 batchTick, uint32 run) noexcept;

// 입자 생성 실행 번호 = 생성 정보 차례 + 1이다.
ROCKS_PLUME_API uint32 PlumeParticleSpawnRun(uint32 spawnInfoIndex) noexcept;

// 이벤트 생성 실행 번호다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.5절):
// 0x80000000 | (Mix(handler, row) & 0x3FFFFFFF). 위 두 bit(10)가 갱신·일반 생성 run(bit31 0)과
// 처리기 run(11)과 겹치지 않게 한다. handler는 처리기 차례, row는 원천 이벤트 행이다.
ROCKS_PLUME_API uint32 PlumeParticleEventSpawnRun(uint32 handler, uint32 row) noexcept;

// 포트 생성 실행 번호 = 0x40000000 | (Mix(PlumePortSpawnRunTag, entry) & 0x3FFFFFFF)다(Docs/Design/
// Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 위 두 bit(01)가 갱신·일반
// 생성(00 — 생성 정보 차례 + 1은 작다)·이벤트 생성(10)·처리기(11)와 겹치지 않는다. entry는 그
// 이미터 포트 생성 목록 차례다.
ROCKS_PLUME_API uint32 PlumeParticlePortSpawnRun(uint32 entry) noexcept;

// 이벤트 처리기 실행 번호 = 0xC0000000 | (Mix(handler, row) & 0x3FFFFFFF)다(8.21.5절).
ROCKS_PLUME_API uint32 PlumeParticleEventRun(uint32 handler, uint32 row) noexcept;

// SpawnedParticles 처리기 한 이벤트 행의 무작위 생성 수다(8.21.5절 — tick 안 무작위는 호스트
// stream이 아닌 해시, PUD158): h = Mix(instanceSeed, Mix(emitterSeed, Mix(emitterTick,
// Mix(PlumeEventSpawnNumberTag, Mix(handler, row))))), 값 = min + int32((uint64(h) × uint64(max −
// min + 1)) >> 32). instanceSeed는 받는 이미터 InstanceSeed(이미터 determinism이면 0),
// emitterSeed는 이미터 시드, emitterTick은 PreTick 뒤 tick 수다. 전제: 0 ≤ min ≤ max.
//
// 사용 예:
//   const int32 count = PlumeEventSpawnNumber(0, seed, tick, 0, row, 1, 4); // [1, 4]
ROCKS_PLUME_API int32 PlumeEventSpawnNumber(int32 instanceSeed, int32 emitterSeed,
                                            uint32 emitterTick, uint32 handler, uint32 row,
                                            int32 min, int32 max) noexcept;

// 입자 스크립트 VM seed = Mix(InstanceSeed, Mix(이미터 시드, Mix(이미터 tick 수, 실행 번호)))다.
// emitterTick은 PreTick에서 늘어난 뒤 값(첫 실행 1)이다.
ROCKS_PLUME_API uint32 PlumeParticleRunSeed(int32 instanceSeed, int32 emitterSeed,
                                            uint32 emitterTick, uint32 run) noexcept;

// AddInstance 때의 시드 뽑기다(UE와 같은 차례 — NiagaraSystemInstance.cpp:856-894): 이미터 slot
// 차례로 InstanceSeed를 하나씩 뽑아 emitterInstanceSeeds에 쓰고(Disabled 이미터도 뽑는다), 그다음
// hasActiveEmitters이고 시스템이 결정성이 아니면 인스턴스 시드를 뽑는다. 반환은 인스턴스 시드다
// (결정성이거나 활성 이미터가 없으면 settings.randomSeed — 활성 이미터가 없는 인스턴스는 곧바로
// Complete라 쓰이지 않는다). 재설정·재초기화도 같은 함수로 다시 뽑는다.
// emitterInstanceSeeds 크기는 settings.emitters 수와 같아야 한다(다르면 Fatal — 덜 뽑으면 뒤
// 인스턴스의 시드가 모두 바뀐다).
//
// 사용 예:
//   int32 emitterSeeds[2];
//   const int32 seed = PlumeDrawInstanceSeeds(settings, stream, emitterSeeds, true);
ROCKS_PLUME_API int32 PlumeDrawInstanceSeeds(const PlumeSystemSimSettings& settings,
                                             RandomStream& stream, Span<int32> emitterInstanceSeeds,
                                             bool hasActiveEmitters) noexcept;

} // namespace rocks
