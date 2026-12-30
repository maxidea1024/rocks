#pragma once

#include <Audio/ControlModulationMath.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>

// 제어 버스 믹스 필터다(Docs/Design/AudioSystem 3.53.6절, UE UpdateMixByFilter). 준 조건을 모두
// 만족하는 단계만 고친다.
//
// 사용 예:
//   ControlMixFilter filter;
//   filter.address = StringView("Music*");
//   (void)audio.SetControlMixByFilter(mixKey, filter, 0.5f, 1.0f);
namespace rocks {

struct ControlMixFilter {
    // 버스 address 패턴이다(OSC 1.0 전체 일치 — 빈 패턴은 조건 없음, 올바르지 않으면
    // InvalidArgument, 빈 address 버스는 빈 패턴에만 맞는다).
    StringView address;
    // 매개변수 객체의 AudioObjectKey다(0 = 조건 없음).
    uint64 parameterKey = 0;
    // 매개변수 종류다(정확히 같은 종류 — UE 클래스 필터, 하위 클래스는 아님).
    Optional<audio::ControlParameterKind> parameterKind;
};

// SaveControlMixProfile이 끝난 결과다. ErrorCode::None이면 사용자 파일에 저장했다.
using ControlMixProfileCallback = Function<void(ErrorCode error)>;

} // namespace rocks
