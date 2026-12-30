#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트 변수(모듈 입력 등)를 아무도 쓰지 않았을 때 맵 읽기가 값을 정하는 방식이다
// (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md PU4f2c1, UE
// ENiagaraDefaultMode — 값과 차례가 같다).
ROCKS_ENUM()
enum class PlumeDefaultMode : uint8 {
    // 읽는 MapGet 핀의 기본값(모듈 입력은 즉시 상수)이다.
    Value = 0,
    // 다른 변수(defaultBinding — 예: Particles.Position)를 읽는다.
    Binding = 1,
    // 기본값 핀에 이은 식이다(PU17 전에는 컴파일이 UnsupportedFeature).
    Custom = 2,
    // 값은 Value와 같고, 앞에서 쓰지 않았으면 진단한다(PU17 전에는 진단이 필요한 읽기가
    // UnsupportedFeature).
    FailIfPreviouslyNotSet = 3,
};

} // namespace rocks
