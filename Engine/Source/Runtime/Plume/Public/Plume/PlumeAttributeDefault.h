#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeId.h>

// 입자 속성 기본값 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 5,
// UE FNiagaraConstants AttrDefaultsValueMap 원소). 생성 단계가 아직 쓰지 않은 속성을 읽으면 이
// 값이다.
//
// 사용 예:
//   const PlumeAttributeDefault* lifetime = FindPlumeAttributeDefault("Particles.Lifetime");
//   // lifetime->floats[0] == 5.0f
namespace rocks {

// 기본값 float 성분 수 상한이다(vec4·color·quat).
inline constexpr usize PlumeAttributeDefaultMaxFloats = 4;
// 기본값 int32 성분 수 상한이다(id).
inline constexpr usize PlumeAttributeDefaultMaxInts = 2;

struct PlumeAttributeDefault {
    // 속성 이름(UE 이름 그대로 — 예 "Particles.Color").
    StringView name;
    PlumeTypeId type;
    // 타입 layout 성분 순서의 값이다(float 성분은 floats, int32 성분은 ints — bool 참은 −1).
    // source가 있으면 쓰지 않는다.
    float floats[PlumeAttributeDefaultMaxFloats] = {};
    int32 ints[PlumeAttributeDefaultMaxInts] = {};
    // 값 대신 읽을 엔진 상수 이름이다(Particles.Position = Engine.Emitter.SimulationPosition).
    // 비면 값이다.
    StringView source;
};

} // namespace rocks
