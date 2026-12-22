#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeEmitterSimSettings.h>
#include <Plume/PlumeSimUserParameter.h>

namespace rocks {

struct PlumeCompiledSystemData;

// 시스템 하나의 실행 설정이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.2절, PUD133). 런타임은 자산 객체 대신 이 값을 받는다. 자산 → 설정 변환은 PU5h
// EffectComponent가 하고, 시험·도구는 직접 채운다.
// - compiled: 읽은 컴파일 결과(ReadPlumeCompiledSystemData). 필수다.
// - determinism·randomSeed: 인스턴스 시드 규칙(8.16.4절 — determinism이면 randomSeed, 아니면 호스트
//   난수).
// - userParameters: 인스턴스 User 저장소의 선언과 기본값.
// - emitters: 이미터마다 설정(compiled->emitters 차례·수와 같아야 한다 — 다르면 InvalidArgument).
//
// 사용 예:
//   const PlumeEmitterSimSettings emitters[] = {PlumeEmitterSimSettings{}};
//   PlumeSystemSimSettings settings;
//   settings.compiled = &data;
//   settings.emitters = emitters;
//
// 수명: compiled와 emitters의 estimate는 이 설정으로 만든 묶음보다 오래 살아야 한다. 나머지
// Span(userParameters·emitters 배열 자체)은 묶음을 만드는 동안만 유효하면 된다(묶음이 복사한다).
struct PlumeSystemSimSettings {
    const PlumeCompiledSystemData* compiled = nullptr;
    bool determinism = false;
    int32 randomSeed = 0;
    Span<const PlumeSimUserParameter> userParameters;
    Span<const PlumeEmitterSimSettings> emitters;
};

} // namespace rocks
