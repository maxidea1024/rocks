#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeSimUserParameter.h>

namespace rocks {

class PlumePortDeferredCalls;
class PlumePortRuntime;
struct PlumeCompiledSystemData;

// 시스템 하나의 실행 설정이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.2절, PUD133). 런타임은 자산 객체 대신 이 값을 받는다. 자산 → 설정 변환은 PU5h
// EffectComponent가 하고, 시험·도구는 직접 채운다.
// - compiled: 읽은 컴파일 결과(ReadPlumeCompiledSystemData). 필수다.
// - determinism·randomSeed: 인스턴스 시드 규칙(8.16.4절 — determinism이면 randomSeed, 아니면 호스트
//   난수).
// - userParameters: 인스턴스 User 저장소의 선언과 기본값(Object 타입은 기본 객체 — 객체 칸이 타입
//   등급과 맞지 않으면 묶음 만들기가 InvalidArgument, PlumeSimUserParameter).
// - emitters: 이미터마다 설정(compiled->emitters 차례·수와 같아야 한다 — 다르면 InvalidArgument).
// - name: 시스템 이름(경고 문구용 — 묶음이 복사한다).
// - supportLargeWorld: LWC tile을 쓴다(자산 supportLargeWorld ∧ 프로젝트 설정 — 넘기는 쪽이
//   계산, 08.19-Pu5eSpaceAndBounds.ko.md 8.19.2절). 거짓이면 tile은 늘 0이다.
// - lwcTileUpdateMode: tile이 바뀔 때 할 일(시스템 override가 없으면 프로젝트 설정 값, UE 기본
//   Rebase).
// - initialOwnerVelocityFromActor: 첫 프레임(나이 0) 소유자 속도를 이전 위치 차·actor 속도로
//   낸다(거짓이면 0 — UE bInitialOwnerVelocityFromActor).
// - fixedBounds: 시스템 고정 경계(무효면 없음 — 유효면 IsWellFormed여야 한다, 아니면
//   InvalidArgument). 이미터 경계 우선순위 2이고 시스템 경계가 된다(8.19.4절).
// - fixedTick: 고정 틱 간격(초 — UE bFixedTickDelta·FixedTickDeltaTime, 8.20.2절). 값이 있으면
// 유한해야 한다(아니면 InvalidArgument). 0 이하면 UE처럼 Tick이
//   아무것도 하지 않는다.
// - warmupTickCount·warmupTickDelta: 활성할 때 미리 돌 tick 수(0 이상)와 간격(유한 — UE
//   WarmupTickCount·WarmupTickDelta, 8.20.3절). 수 > 0이고 간격 > 1e-8이면 warmup한다. 어기면
//   InvalidArgument. 자산 warmup.time → 수 변환은 넘기는 쪽 몫이다.
// - tickGroup: 호스트 무리 번호(08.22-Pu5hWorldAndComponent.ko.md 8.22.2절 — 기본 0). 호스트는
//   해석하지 않고 PlumeSimulationHost::TickGroup이 같은 번호 묶음만 돈다. World 연결은 Plume
//   phase 번호를 넣는다.
// - ports: 포트 근원마다 실행 객체다(compiled->portSources 차례 — Docs/Design/Plume/09-DataPorts/
//   09.10-Pu8dPortRuntime.ko.md 9.10.3절). Object 근원은 실행 객체, User 근원 자리는
//   null이다(인스턴스 userPorts가 준다). 수가 portSources와 다르거나, Object 자리가 null이거나 User
//   자리가 null이 아니면 InvalidArgument다. 근원 타입이 포트 등록표에 없으면 CorruptData다.
// - deferredCalls: 호스트 없이 만든 묶음(시험·도구)의 미룬 호출 보관함(Docs/Design/Plume/
//   09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절 — 묶음보다 오래 살아야 한다). null이면 묶음이
//   자기 보관함을 쓴다(PlumeSystemBatch::DeferredCalls). 호스트 AddSystem에 주면 InvalidArgument다
//   (호스트 묶음은 호스트 보관함을 쓴다).
//
// 사용 예:
//   const PlumeEmitterSimSettings emitters[] = {PlumeEmitterSimSettings{}};
//   PlumeSystemSimSettings settings;
//   settings.compiled = &data;
//   settings.emitters = emitters;
//
// 수명: compiled와 emitters의 estimate, ports가 가리키는 실행 객체는 이 설정으로 만든 묶음보다 오래
// 살아야 한다. 나머지 Span(userParameters·emitters·ports 배열 자체)은 묶음을 만드는 동안만 유효하면
// 된다(묶음이 복사한다).
struct PlumeSystemSimSettings {
    const PlumeCompiledSystemData* compiled = nullptr;
    bool determinism = false;
    int32 randomSeed = 0;
    Span<const PlumeSimUserParameter> userParameters;
    Span<const PlumeEmitterSimSettings> emitters;
    StringView name;
    bool supportLargeWorld = true;
    PlumeLwcTileUpdateMode lwcTileUpdateMode = PlumeLwcTileUpdateMode::Rebase;
    bool initialOwnerVelocityFromActor = true;
    PlumeBounds fixedBounds;
    Optional<float> fixedTick;
    int32 warmupTickCount = 0;
    float warmupTickDelta = 0.0f;
    uint32 tickGroup = 0;
    Span<const PlumePortRuntime* const> ports;
    PlumePortDeferredCalls* deferredCalls = nullptr;
};

} // namespace rocks
