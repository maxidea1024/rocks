#pragma once

#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeCook/PlumePortEmitterDependencies.h>
#include <PlumeCook/PlumePortOwnerLookup.h>

namespace rocks {

class ObjectRegistry;

// compiled(형식 읽기 결과)의 이미터마다 포트 이미터 의존을 모은다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.8절, UE ComputeEmittersExecutionOrder의 GetEmitterDependencies).
// 쿠킹 처리기와 에디터 실행(PU8d·PU16)이 함께 쓰고, 결과를 이미터 판 의존에 더해 다시 컴파일한다.
// - 범위: 활성 이미터 slot의 입자 생성·입자 갱신·시뮬레이션 단계 스크립트 원소가 쓰는 근원이다
//   (이미터 생성·갱신은 시스템 스크립트이고 이벤트 처리기와 함께 보지 않는다 — UE 그대로, 단계는
//   UE가 GPU 합본 계산 스크립트에서 찾는 것과 같다).
// - Object 근원: origin 원소의 그래프 주인(owners — 사본이 아니라 원본)의 portDefaults에서 그
// 노드의
//   첫 원소 객체에 PlumeDataPort::EmitterDependencies를 묻는다(원소·객체가 없으면 의존 없음).
// - User 근원: 시스템(owners.FindSystem)의 같은 이름 DataPort User 매개변수 기본 객체에 묻는다
//   (override는 차례에 들어가지 않는다 — UE도 자산 DI만 본다). 기본 객체가 없으면 의존 없음이다.
// - class가 포트가 아닌 객체(TypeMismatch)는 의존 없음으로 본다. 쿠킹의 portDefaults·User 포트
//   검사가 같은 객체를 Error로 알린다.
// - 이름은 compiled.emitters의 slot 이름(ASCII 대소문자 무시)으로 id가 된다. 자기 이름은 빼고, 없는
//   이름은 out.missing에 남긴다(부르는 쪽이 알린다).
// - 속성 읽기(out.attributeReads — 09.16-Pu8f5ParticleRead.ko.md 9.16.6절): 모든 스크립트(시스템
//   생성·갱신, 활성 이미터의 입자 생성·갱신·이벤트 처리기·단계)의 포트 원소 근원에 같은 길로
//   PlumeDataPort::ReadsEmitterAttributes를 묻는다. owner는 원소를 쓰는 이미터(이미터 스크립트면 그
//   이미터, 시스템 스크립트면 원소 sourceEmitter — 비면 없음)를, 이름은 slot 이름으로 찾은 이미터를
//   표시한다. 찾지 못한 이름은 건너뛴다(실행이 경고한다).
//
// 사용 예:
//   PlumePortEmitterDependencies dependencies(allocator);
//   if (auto collected = PlumeCollectPortEmitterDependencies(registry, access, compiled, owners,
//                                                           dependencies);
//       !collected) { return collected; }
//
// 오류: 근원·origin·포트 원소의 source가 compiled 안 범위 밖이거나 origin 주인 종류가 None
// InvalidArgument, Registry에 이름 pool이 없음 Unsupported, 주인 찾기·빌리기 오류, 포트의
// EmitterDependencies·ReadsEmitterAttributes 오류, OutOfMemory. 실패하면 out을 비운다. 편집
// 데이터가 없는 빌드는 Unsupported다. 스레드: registry 소유 스레드다(주인·포트를 잠깐씩 빌린다).
ROCKS_PLUMECOOK_API Result<void>
PlumeCollectPortEmitterDependencies(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    const PlumeCompiledSystemData& compiled,
                                    const PlumePortOwnerLookup& owners,
                                    PlumePortEmitterDependencies& out) noexcept;

} // namespace rocks
